#include "key_index.h"

#include <algorithm>
#include <mutex>

namespace jpnorm {

void KeyIndex::set(uint32_t slot, const std::vector<std::string>& values_in) {
	std::vector<std::string> values;
	for (const auto& v : values_in) {
		if (!v.empty() && std::find(values.begin(), values.end(), v) == values.end()) values.push_back(v);
	}

	// Normalize strings we have not seen, without holding the lock (MeCab can be slow).
	std::vector<std::pair<std::string, FieldKeys>> fresh;
	{
		std::shared_lock lock(mutex_);
		for (const auto& v : values) {
			if (!by_text_.count(v)) fresh.emplace_back(v, FieldKeys{});
		}
	}
	for (auto& [text, keys] : fresh) keys = key_fn_(text);

	std::unique_lock lock(mutex_);
	std::vector<uint32_t> ids;
	ids.reserve(values.size());
	for (const auto& v : values) {
		auto it = by_text_.find(v);
		if (it != by_text_.end()) {
			++strings_[it->second].refs;
			ids.push_back(it->second);
			continue;
		}
		auto f = std::find_if(fresh.begin(), fresh.end(), [&](const auto& p) { return p.first == v; });
		// Normally present; if another thread erased it meanwhile and we did not compute it, do it now.
		FieldKeys keys = f != fresh.end() ? std::move(f->second) : key_fn_(v);
		ids.push_back(intern_locked(v, std::move(keys)));
	}

	if (slot >= slots_.size()) {
		slots_.resize(slot + 1);
		used_.resize(slot + 1, 0);
	}
	erase_locked(slot);
	slots_[slot] = std::move(ids);
	used_[slot] = 1;
	++used_count_;
}

uint32_t KeyIndex::intern_locked(const std::string& text, FieldKeys&& keys) {
	uint32_t id;
	if (!free_strings_.empty()) {
		id = free_strings_.back();
		free_strings_.pop_back();
	} else {
		id = (uint32_t)strings_.size();
		strings_.emplace_back();
	}
	Str& s = strings_[id];
	s.text = text;
	s.keys = std::move(keys);
	s.refs = 1;
	by_text_.emplace(text, id);
	return id;
}

void KeyIndex::release_locked(uint32_t id) {
	Str& s = strings_[id];
	if (--s.refs == 0) {
		by_text_.erase(s.text);
		s.text.clear();
		s.text.shrink_to_fit();
		s.keys = FieldKeys{};
		free_strings_.push_back(id);
	}
}

void KeyIndex::erase_locked(uint32_t slot) {
	if (slot >= slots_.size() || !used_[slot]) return;
	for (uint32_t id : slots_[slot]) release_locked(id);
	slots_[slot].clear();
	slots_[slot].shrink_to_fit();
	used_[slot] = 0;
	--used_count_;
}

void KeyIndex::erase(uint32_t slot) {
	std::unique_lock lock(mutex_);
	erase_locked(slot);
}

void KeyIndex::clear() {
	std::unique_lock lock(mutex_);
	strings_.clear();
	free_strings_.clear();
	by_text_.clear();
	slots_.clear();
	used_.clear();
	used_count_ = 0;
}

std::vector<uint32_t> KeyIndex::search(const std::vector<QueryToken>& query) const {
	std::shared_lock lock(mutex_);
	std::vector<uint32_t> out;

	// hits[t][id]: does token t match unique string id?
	std::vector<std::vector<uint8_t>> hits(query.size());
	for (size_t t = 0; t < query.size(); ++t) {
		auto& h = hits[t];
		h.assign(strings_.size(), 0);
		for (size_t id = 0; id < strings_.size(); ++id) {
			if (strings_[id].refs && token_matches(query[t], strings_[id].keys)) h[id] = 1;
		}
	}

	for (uint32_t slot = 0; slot < slots_.size(); ++slot) {
		if (!used_[slot]) continue;
		bool all = true;
		for (const auto& h : hits) {
			bool any = false;
			for (uint32_t id : slots_[slot]) {
				if (h[id]) { any = true; break; }
			}
			if (!any) { all = false; break; }
		}
		if (all) out.push_back(slot);
	}
	return out;
}

size_t KeyIndex::rekey(const TextPred& pred) {
	std::vector<std::string> texts;
	{
		std::shared_lock lock(mutex_);
		for (const auto& s : strings_)
			if (s.refs && pred(s.text)) texts.push_back(s.text);
	}
	std::vector<FieldKeys> keys;
	keys.reserve(texts.size());
	for (const auto& t : texts) keys.push_back(key_fn_(t)); // outside the lock

	std::unique_lock lock(mutex_);
	for (size_t i = 0; i < texts.size(); ++i) {
		auto it = by_text_.find(texts[i]);
		if (it != by_text_.end()) strings_[it->second].keys = std::move(keys[i]);
	}
	return texts.size();
}

size_t KeyIndex::count_slots(const TextPred& pred) const {
	std::shared_lock lock(mutex_);
	std::vector<uint8_t> hit(strings_.size(), 0);
	bool any = false;
	for (size_t id = 0; id < strings_.size(); ++id) {
		if (strings_[id].refs && pred(strings_[id].text)) {
			hit[id] = 1;
			any = true;
		}
	}
	if (!any) return 0;
	size_t n = 0;
	for (uint32_t slot = 0; slot < slots_.size(); ++slot) {
		if (!used_[slot]) continue;
		for (uint32_t id : slots_[slot]) {
			if (hit[id]) { ++n; break; }
		}
	}
	return n;
}

bool KeyIndex::keys_of(std::string_view text, FieldKeys& out) const {
	std::shared_lock lock(mutex_);
	auto it = by_text_.find(std::string(text));
	if (it == by_text_.end()) return false;
	out = strings_[it->second].keys;
	return true;
}

size_t KeyIndex::slot_count() const {
	std::shared_lock lock(mutex_);
	return used_count_;
}

size_t KeyIndex::string_count() const {
	std::shared_lock lock(mutex_);
	return by_text_.size();
}

} // namespace jpnorm
