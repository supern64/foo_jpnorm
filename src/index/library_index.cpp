#include "stdafx.h"

#include "library_index.h"

#include "config.h"
#include "engine.h"
#include "version.h"

#include "normalize/key_index.h"
#include "normalize/normalizer.h"
#include "normalize/query_syntax.h"
#include "normalize/fold.h"
#include "store/overrides.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <unordered_set>
#include <unordered_map>

namespace jpnorm {


namespace {

// Tracks per SQLite transaction while indexing. Bounds how long a cache lookup elsewhere waits.
constexpr size_t kChunk = 256;

enum class JobKind {
	Reset,   // index `items` from scratch
	Update,  // (re)index `items`
	Remove,  // drop `items`
	Rekey,   // recompute strings containing one of `texts` (phrase overrides changed)
	Paths,   // re-index the tracks whose path is one of `texts` (field overrides moved)
};

struct Job {
	JobKind kind;
	metadb_handle_list items;
	std::vector<std::string> texts; // Rekey: phrases; Paths: file paths; Reset: indexed fields
	Options opt;                    // Reset: matching rules
};

// A field value with a field override is indexed as "text \x1F reading": the text still matches
// as typed, the reading replaces the automatic one. Identical pairs are still shared.
constexpr char kOverrideSep = '\x1F';

FieldKeys field_keys(std::string_view value, const Options& opt) {
	const Reader* reader = engine_reader();
	const size_t sep = value.find(kOverrideSep);
	if (sep == std::string_view::npos) return make_field_keys(value, opt, reader);
	FieldKeys keys = make_field_keys(value.substr(sep + 1), opt, reader);
	keys.raw = make_field_keys(value.substr(0, sep), opt, nullptr).raw;
	return keys;
}

std::vector<std::string> field_values(const metadb_handle_ptr& track, const std::vector<std::string>& fields) {
	std::vector<std::string> out;
	metadb_info_container::ptr info;
	if (!track->get_info_ref(info)) return out;
	const file_info& fi = info->info();
	const Overrides& overrides = engine_overrides();
	const bool any_overrides = overrides.has_field_overrides();
	const playable_location& loc = track->get_location();
	for (const std::string& f : fields) {
		const t_size idx = fi.meta_find(f.c_str());
		if (idx == SIZE_MAX) continue;
		const t_size n = fi.meta_enum_value_count(idx);
		for (t_size v = 0; v < n; ++v) {
			const char* text = fi.meta_enum_value(idx, v);
			std::optional<std::string> reading;
			if (any_overrides) reading = overrides.field_reading(loc.get_path(), loc.get_subsong(), f, text);
			if (reading) out.push_back(std::string(text) + kOverrideSep + *reading);
			else out.emplace_back(text);
		}
	}
	return out;
}

} // namespace

struct LibraryIndex::Impl {
	// Fields and matching rules in use; replaced from the config by each Reset job. Written by the
	// worker under a unique map_mutex lock, so search() reads them under its shared lock.
	std::vector<std::string> fields = config::indexed_fields();
	Options opt = config::match_options();
	KeyIndex keys{ [this](std::string_view v) { return field_keys(v, opt); } };

	// slot <-> handle. Written only by the worker; search() reads under a shared lock and holds it
	// across KeyIndex::search so a slot is never reused mid-search.
	mutable std::shared_mutex map_mutex;
	std::vector<metadb_handle_ptr> by_slot;
	std::unordered_map<const metadb_handle*, uint32_t> slot_of;
	std::vector<uint32_t> free_slots;

	std::mutex queue_mutex;
	std::condition_variable queue_cv;
	std::deque<Job> queue;
	bool stopping = false;
	std::thread worker;
	std::atomic<bool> is_ready{ false };

	// Library callbacks; created in start() on the main thread.
	struct Callback : library_callback_v2_dynamic_impl_base {
		Impl& impl;
		explicit Callback(Impl& i) : impl(i) {}
		void on_items_added(metadb_handle_list_cref items) override { impl.enqueue(JobKind::Update, items); }
		void on_items_removed(metadb_handle_list_cref items) override { impl.enqueue(JobKind::Remove, items); }
		void on_items_modified_v2(metadb_handle_list_cref items, metadb_io_callback_v2_data&) override { impl.enqueue(JobKind::Update, items); }
		void on_library_initialized() override { impl.reset_from_library(); }
	};
	std::unique_ptr<Callback> callback;

	// Main-thread listeners.
	std::map<uint32_t, Listener> listeners;
	uint32_t next_listener = 1;
	std::atomic<bool> notify_pending{ false };

	void enqueue(JobKind kind, metadb_handle_list_cref items, std::vector<std::string> texts = {}) {
		if ((kind == JobKind::Update || kind == JobKind::Remove) && items.get_count() == 0) return;
		if ((kind == JobKind::Rekey || kind == JobKind::Paths) && texts.empty()) return;
		{
			std::lock_guard lock(queue_mutex);
			if (stopping) return;
			queue.push_back(Job{ kind, items, std::move(texts), {} });
		}
		queue_cv.notify_one();
	}

	// Main thread. Also picks up changed fields and matching rules.
	void reset_from_library() {
		metadb_handle_list all;
		library_manager::get()->get_all_items(all);
		{
			std::lock_guard lock(queue_mutex);
			if (stopping) return;
			queue.push_back(Job{ JobKind::Reset, all, config::indexed_fields(), config::match_options() });
		}
		queue_cv.notify_one();
	}

	void run() {
		for (;;) {
			Job job;
			{
				std::unique_lock lock(queue_mutex);
				queue_cv.wait(lock, [&] { return stopping || !queue.empty(); });
				if (stopping) return;
				job = std::move(queue.front());
				queue.pop_front();
			}
			try {
				process(job);
			} catch (const std::exception& e) {
				FB2K_console_formatter() << JPNORM_NAME ": indexing error: " << e.what();
			}
			notify_listeners();
		}
	}

	bool should_stop() {
		std::lock_guard lock(queue_mutex);
		return stopping;
	}

	void process(const Job& job) {
		if (job.kind == JobKind::Rekey) {
			std::vector<std::u32string> phrases;
			for (const auto& t : job.texts)
				if (auto f = fold_width(t); !f.empty()) phrases.push_back(std::move(f));
			keys.rekey([&](const std::string& text) {
				const std::u32string folded = fold_width(text);
				for (const auto& p : phrases)
					if (folded.find(p) != std::u32string::npos) return true;
				return false;
			});
			return;
		}
		if (job.kind == JobKind::Paths) {
			const std::unordered_set<std::string> paths(job.texts.begin(), job.texts.end());
			Job update{ JobKind::Update, {}, {} };
			{
				std::shared_lock lock(map_mutex);
				for (const auto& h : by_slot)
					if (h.is_valid() && paths.count(h->get_path())) update.items.add_item(h);
			}
			if (update.items.get_count()) process(update);
			return;
		}

		const auto t0 = std::chrono::steady_clock::now();
		const size_t n = job.items.get_count();

		if (job.kind == JobKind::Remove) {
			std::unique_lock lock(map_mutex);
			for (size_t i = 0; i < n; ++i) {
				auto it = slot_of.find(job.items[i].get_ptr());
				if (it == slot_of.end()) continue;
				keys.erase(it->second);
				by_slot[it->second].release();
				free_slots.push_back(it->second);
				slot_of.erase(it);
			}
			return;
		}

		if (job.kind == JobKind::Reset) {
			std::unique_lock lock(map_mutex);
			fields = job.texts;
			opt = job.opt;
			keys.clear();
			by_slot.clear();
			slot_of.clear();
			free_slots.clear();
		}

		for (size_t start = 0; start < n; start += kChunk) {
			if (should_stop()) return;
			const auto batch = engine_cache_batch();
			for (size_t i = start; i < n && i < start + kChunk; ++i) {
				const metadb_handle_ptr& track = job.items[i];
				uint32_t slot;
				{
					std::unique_lock lock(map_mutex);
					auto it = slot_of.find(track.get_ptr());
					if (it != slot_of.end()) {
						slot = it->second;
					} else {
						if (!free_slots.empty()) {
							slot = free_slots.back();
							free_slots.pop_back();
							by_slot[slot] = track;
						} else {
							slot = (uint32_t)by_slot.size();
							by_slot.push_back(track);
						}
						slot_of.emplace(track.get_ptr(), slot);
					}
				}
				keys.set(slot, field_values(track, fields)); // MeCab runs here, outside map_mutex
			}
		}

		if (job.kind == JobKind::Reset) {
			const bool first = !is_ready.exchange(true);
			const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
			FB2K_console_formatter() << JPNORM_NAME ": indexed " << (uint64_t)keys.slot_count() << " tracks ("
				<< (uint64_t)keys.string_count() << " unique field values) in " << (int64_t)ms << " ms"
				<< (first ? "" : " (library reloaded)");
		}
	}

	void notify_listeners() {
		if (notify_pending.exchange(true)) return;
		fb2k::inMainThread([this] {
			notify_pending = false;
			// Copy: a listener may remove itself.
			const auto copy = listeners;
			for (const auto& [id, fn] : copy) fn();
		});
	}
};

LibraryIndex::LibraryIndex() : impl_(new Impl) {}

LibraryIndex& LibraryIndex::get() {
	static LibraryIndex instance; // intentionally never destroyed: stop() releases everything
	return instance;
}

void LibraryIndex::start() {
	Impl& d = *impl_;
	{
		std::lock_guard lock(d.queue_mutex);
		d.stopping = false;
	}
	d.callback = std::make_unique<Impl::Callback>(d);
	d.worker = std::thread([&d] {
		SetThreadDescription(GetCurrentThread(), L"jpnorm library index");
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
		d.run();
	});
	// If the library finished loading before us, on_library_initialized will not come.
	if (library_manager_v4::get()->is_initialized()) d.reset_from_library();
}

void LibraryIndex::stop() {
	Impl& d = *impl_;
	d.callback.reset();
	{
		std::lock_guard lock(d.queue_mutex);
		d.stopping = true;
		d.queue.clear();
	}
	d.queue_cv.notify_all();
	if (d.worker.joinable()) d.worker.join();
	std::unique_lock lock(d.map_mutex);
	d.keys.clear();
	d.by_slot.clear();
	d.slot_of.clear();
	d.free_slots.clear();
	d.listeners.clear();
}

bool LibraryIndex::ready() const { return impl_->is_ready; }

size_t LibraryIndex::track_count() const { return impl_->keys.slot_count(); }

metadb_handle_list LibraryIndex::search(const char* filter, abort_callback& abort) const {
	const Impl& d = *impl_;
	metadb_handle_list out;
	std::string query;

	if (fb2k_query_syntax(filter ? filter : "", query)) {
		search_filter_v2::ptr f;
		try {
			f = search_filter_manager_v2::get()->create_ex(query.c_str(), nullptr, search_filter_manager_v2::KFlagSuppressNotify);
		} catch (const std::exception&) {
			// Not a valid query after all ("rock AND"): search it as text below.
		}
		if (f.is_valid()) {
			{
				std::shared_lock lock(d.map_mutex);
				for (const auto& h : d.by_slot)
					if (h.is_valid()) out.add_item(h);
			}
			pfc::array_t<bool> mask;
			mask.set_size(out.get_count());
			f->test_multi_ex(out, mask.get_ptr(), abort);
			out.filter_mask(mask.get_ptr());
			return out;
		}
	}

	// An empty filter skips engine_reader(), which may still be loading the dictionary at startup.
	const bool empty = !filter || !*filter;
	Options opt;
	{
		std::shared_lock lock(d.map_mutex);
		opt = d.opt;
	}
	const std::vector<QueryToken> tokens = empty ? std::vector<QueryToken>{} : make_query(filter, opt, engine_reader());
	std::shared_lock lock(d.map_mutex);
	const std::vector<uint32_t> slots = d.keys.search(tokens);
	out.prealloc(slots.size());
	for (uint32_t s : slots)
		if (s < d.by_slot.size() && d.by_slot[s].is_valid()) out.add_item(d.by_slot[s]);
	return out;
}

void LibraryIndex::rebuild() { impl_->reset_from_library(); }

size_t LibraryIndex::string_count() const { return impl_->keys.string_count(); }

void LibraryIndex::reindex(metadb_handle_list_cref items) { impl_->enqueue(JobKind::Update, items); }

void LibraryIndex::reindex_paths(std::vector<std::string> paths) { impl_->enqueue(JobKind::Paths, metadb_handle_list(), std::move(paths)); }

void LibraryIndex::phrases_changed(std::vector<std::string> phrases) { impl_->enqueue(JobKind::Rekey, metadb_handle_list(), std::move(phrases)); }

size_t LibraryIndex::count_tracks_containing(std::string_view phrase) const {
	const std::u32string p = fold_width(phrase);
	if (p.empty()) return 0;
	return impl_->keys.count_slots([&](const std::string& text) {
		const size_t sep = text.find(kOverrideSep); // the literal text, not a field override's reading
		return fold_width(std::string_view(text).substr(0, sep)).find(p) != std::u32string::npos;
	});
}

uint32_t LibraryIndex::add_listener(Listener fn) {
	const uint32_t id = impl_->next_listener++;
	impl_->listeners.emplace(id, std::move(fn));
	return id;
}

void LibraryIndex::remove_listener(uint32_t id) { impl_->listeners.erase(id); }

namespace {

// Field overrides follow files that foobar2000 moves or renames.
class MoveTracker : public file_operation_callback {
public:
	void on_files_deleted_sorted(const pfc::list_base_const_t<const char*>&) override {}
	void on_files_copied_sorted(const pfc::list_base_const_t<const char*>&, const pfc::list_base_const_t<const char*>&) override {}
	void on_files_moved_sorted(const pfc::list_base_const_t<const char*>& from, const pfc::list_base_const_t<const char*>& to) override {
		Overrides& overrides = engine_overrides();
		if (!overrides.has_field_overrides()) return;
		std::vector<std::string> moved;
		const size_t n = (std::min)(from.get_count(), to.get_count());
		for (size_t i = 0; i < n; ++i)
			if (overrides.move_path(from[i], to[i])) moved.emplace_back(to[i]);
		if (!moved.empty()) LibraryIndex::get().reindex_paths(std::move(moved));
	}
};
FB2K_SERVICE_FACTORY(MoveTracker);

} // namespace
} // namespace jpnorm
