#include "overrides.h"

#include "reading_store.h"

#include "normalize/fold.h"
#include "normalize/text_util.h"

#include <algorithm>
#include <charconv>
#include <mutex>
#include <tuple>
#include <unordered_map>

namespace jpnorm {

struct Overrides::PhraseTable {
	struct Entry {
		std::u32string folded;
		std::string reading;
	};
	std::vector<Entry> entries;                                   // longest first
	std::unordered_map<char32_t, std::vector<uint32_t>> by_first; // first char -> entries, longest first

	// Length of the longest phrase starting at text[i] and its entry, or 0.
	size_t match(std::u32string_view text, size_t i, const Entry** out) const {
		auto it = by_first.find(text[i]);
		if (it == by_first.end()) return 0;
		for (uint32_t e : it->second) {
			const auto& f = entries[e].folded;
			if (text.compare(i, f.size(), f) == 0) {
				*out = &entries[e];
				return f.size();
			}
		}
		return 0;
	}
};

namespace {

bool is_trim(char32_t c) { return c == U' ' || c == U'\t' || c == U'\r' || c == U'\n' || c == U'　'; }

std::string trim(std::string_view s) {
	std::u32string u = utf8_to_u32(s);
	size_t a = 0, b = u.size();
	while (a < b && is_trim(u[a])) ++a;
	while (b > a && is_trim(u[b - 1])) --b;
	return u32_to_utf8(std::u32string_view(u).substr(a, b - a));
}

auto key(const FieldOverride& o) { return std::tie(o.path, o.subsong, o.field, o.text); }

bool same_key(const FieldOverride& o, std::string_view path, uint32_t subsong, std::string_view field, std::string_view text) {
	return o.path == path && o.subsong == subsong && o.field == field && o.text == text;
}

// ---- TSV -------------------------------------------------------------------------------------

std::string escape(std::string_view s) {
	std::string out;
	out.reserve(s.size());
	for (char c : s) {
		switch (c) {
		case '\\': out += "\\\\"; break;
		case '\t': out += "\\t"; break;
		case '\n': out += "\\n"; break;
		case '\r': out += "\\r"; break;
		default: out += c;
		}
	}
	return out;
}

std::string unescape(std::string_view s) {
	std::string out;
	out.reserve(s.size());
	for (size_t i = 0; i < s.size(); ++i) {
		if (s[i] != '\\' || i + 1 == s.size()) {
			out += s[i];
			continue;
		}
		switch (s[++i]) {
		case 't': out += '\t'; break;
		case 'n': out += '\n'; break;
		case 'r': out += '\r'; break;
		default: out += s[i]; break; // \\ and anything unknown
		}
	}
	return out;
}

std::vector<std::string> split_tabs(std::string_view line) {
	std::vector<std::string> out;
	size_t pos = 0;
	for (;;) {
		const size_t t = line.find('\t', pos);
		out.push_back(unescape(line.substr(pos, t == std::string_view::npos ? std::string_view::npos : t - pos)));
		if (t == std::string_view::npos) break;
		pos = t + 1;
	}
	return out;
}

} // namespace

std::string Overrides::fold_phrase(std::string_view phrase) { return u32_to_utf8(fold_width(phrase)); }

Overrides::Overrides(ReadingStore* store) : store_(store) {
	if (store_) {
		for (auto& r : store_->load_phrases()) phrases_.push_back({ std::move(r.phrase), std::move(r.reading) });
		for (auto& r : store_->load_field_overrides()) {
			fields_.push_back({ std::move(r.path), r.subsong, std::move(r.field), std::move(r.text), std::move(r.reading) });
		}
	}
	std::sort(phrases_.begin(), phrases_.end(), [](const auto& a, const auto& b) { return a.phrase < b.phrase; });
	std::sort(fields_.begin(), fields_.end(), [](const auto& a, const auto& b) { return key(a) < key(b); });
	rebuild_phrase_table_locked();
}

Overrides::~Overrides() = default;

// ---- phrases ----------------------------------------------------------------------------------

std::vector<PhraseOverride> Overrides::phrases() const {
	std::shared_lock lock(mutex_);
	return phrases_;
}

bool Overrides::set_phrase(std::string_view phrase_in, std::string_view reading_in) {
	const std::string phrase = trim(phrase_in);
	const std::string reading = trim(reading_in);
	if (phrase.empty()) return false;
	if (reading.empty()) return remove_phrase(phrase);

	std::unique_lock lock(mutex_);
	// Phrases that fold to the same text (Ｒ and R) are one phrase: the new spelling replaces it.
	const std::string folded = fold_phrase(phrase);
	auto it = std::find_if(phrases_.begin(), phrases_.end(), [&](const auto& p) { return fold_phrase(p.phrase) == folded; });
	if (it != phrases_.end()) {
		if (it->phrase == phrase && it->reading == reading) return false;
		if (store_ && it->phrase != phrase) store_->delete_phrase(it->phrase);
		phrases_.erase(it);
	}
	phrases_.push_back({ phrase, reading });
	std::sort(phrases_.begin(), phrases_.end(), [](const auto& a, const auto& b) { return a.phrase < b.phrase; });
	if (store_) store_->put_phrase(phrase, reading);
	rebuild_phrase_table_locked();
	return true;
}

bool Overrides::remove_phrase(std::string_view phrase_in) {
	const std::string folded = fold_phrase(trim(phrase_in));
	std::unique_lock lock(mutex_);
	auto it = std::find_if(phrases_.begin(), phrases_.end(), [&](const auto& p) { return fold_phrase(p.phrase) == folded; });
	if (it == phrases_.end()) return false;
	if (store_) store_->delete_phrase(it->phrase);
	phrases_.erase(it);
	rebuild_phrase_table_locked();
	return true;
}

void Overrides::rebuild_phrase_table_locked() {
	auto t = std::make_shared<PhraseTable>();
	for (const auto& p : phrases_) {
		std::u32string f = fold_width(p.phrase);
		if (!f.empty()) t->entries.push_back({ std::move(f), p.reading });
	}
	std::stable_sort(t->entries.begin(), t->entries.end(), [](const auto& a, const auto& b) { return a.folded.size() > b.folded.size(); });
	for (uint32_t i = 0; i < t->entries.size(); ++i) t->by_first[t->entries[i].folded[0]].push_back(i);
	table_ = std::move(t);
}

std::shared_ptr<const Overrides::PhraseTable> Overrides::phrase_table() const {
	std::shared_lock lock(mutex_);
	return table_;
}

// ---- field overrides ------------------------------------------------------------------------------

std::optional<std::string> Overrides::field_reading(std::string_view path, uint32_t subsong, std::string_view field, std::string_view text) const {
	std::shared_lock lock(mutex_);
	auto it = std::lower_bound(fields_.begin(), fields_.end(), std::make_tuple(path, subsong, field, text), [](const FieldOverride& o, const auto& k) {
		return std::tie(o.path, o.subsong, o.field, o.text) < std::tie(std::get<0>(k), std::get<1>(k), std::get<2>(k), std::get<3>(k));
	});
	if (it != fields_.end() && same_key(*it, path, subsong, field, text)) return it->reading;
	return std::nullopt;
}

std::vector<FieldOverride> Overrides::field_overrides() const {
	std::shared_lock lock(mutex_);
	return fields_;
}

bool Overrides::has_field_overrides() const {
	std::shared_lock lock(mutex_);
	return !fields_.empty();
}

bool Overrides::set_field(const FieldOverride& in) {
	FieldOverride o = in;
	o.reading = trim(o.reading);
	if (o.reading.empty()) return remove_field(o.path, o.subsong, o.field, o.text);

	std::unique_lock lock(mutex_);
	auto it = std::lower_bound(fields_.begin(), fields_.end(), o, [](const auto& a, const auto& b) { return key(a) < key(b); });
	if (it != fields_.end() && key(*it) == key(o)) {
		if (it->reading == o.reading) return false;
		it->reading = o.reading;
	} else {
		fields_.insert(it, o);
	}
	if (store_) store_->put_field_override({ o.path, o.subsong, o.field, o.text, o.reading });
	return true;
}

bool Overrides::remove_field(std::string_view path, uint32_t subsong, std::string_view field, std::string_view text) {
	std::unique_lock lock(mutex_);
	auto it = std::find_if(fields_.begin(), fields_.end(), [&](const auto& o) { return same_key(o, path, subsong, field, text); });
	if (it == fields_.end()) return false;
	fields_.erase(it);
	if (store_) store_->delete_field_override(path, subsong, field, text);
	return true;
}

size_t Overrides::move_path(std::string_view from, std::string_view to) {
	if (from == to) return 0;
	std::unique_lock lock(mutex_);
	std::vector<FieldOverride> moved;
	fields_.erase(std::remove_if(fields_.begin(), fields_.end(), [&](FieldOverride& o) {
		if (o.path != from) return false;
		moved.push_back(std::move(o));
		return true;
	}), fields_.end());
	if (moved.empty()) return 0;
	for (auto& o : moved) {
		o.path = std::string(to);
		// An override already at the destination for the same field value is replaced.
		auto it = std::find_if(fields_.begin(), fields_.end(), [&](const auto& x) { return key(x) == key(o); });
		if (it != fields_.end()) *it = std::move(o);
		else fields_.push_back(std::move(o));
	}
	std::sort(fields_.begin(), fields_.end(), [](const auto& a, const auto& b) { return key(a) < key(b); });
	if (store_) store_->move_field_overrides(from, to);
	return moved.size();
}

// ---- TSV --------------------------------------------------------------------------------------------

std::string Overrides::export_tsv() const {
	std::shared_lock lock(mutex_);
	std::string out = "# foo_jpnorm reading overrides\n"
		"# phrase<TAB>phrase<TAB>reading\n"
		"# field<TAB>path<TAB>subsong<TAB>field<TAB>text<TAB>reading\n";
	for (const auto& p : phrases_) out += "phrase\t" + escape(p.phrase) + "\t" + escape(p.reading) + "\n";
	for (const auto& f : fields_) {
		out += "field\t" + escape(f.path) + "\t" + std::to_string(f.subsong) + "\t" + escape(f.field) + "\t" + escape(f.text) + "\t" +
			escape(f.reading) + "\n";
	}
	return out;
}

Overrides::ImportResult Overrides::import_tsv(std::string_view tsv) {
	ImportResult r;
	if (tsv.size() >= 3 && tsv.substr(0, 3) == "\xEF\xBB\xBF") tsv.remove_prefix(3); // UTF-8 BOM
	size_t pos = 0;
	while (pos < tsv.size()) {
		size_t end = tsv.find('\n', pos);
		if (end == std::string_view::npos) end = tsv.size();
		std::string_view line = tsv.substr(pos, end - pos);
		pos = end + 1;
		if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
		if (line.empty() || line[0] == '#') continue;

		const auto cols = split_tabs(line);
		if (cols[0] == "phrase" && cols.size() == 3 && !trim(cols[1]).empty() && !trim(cols[2]).empty()) {
			if (set_phrase(cols[1], cols[2])) r.changed_phrases.push_back(cols[1]);
			++r.phrases;
		} else if (cols[0] == "field" && cols.size() == 6 && !cols[1].empty() && !trim(cols[5]).empty()) {
			uint32_t subsong = 0;
			const auto& s = cols[2];
			if (std::from_chars(s.data(), s.data() + s.size(), subsong).ec != std::errc{}) {
				++r.skipped;
				continue;
			}
			if (set_field({ cols[1], subsong, cols[3], cols[4], cols[5] })) r.changed_paths.push_back(cols[1]);
			++r.fields;
		} else {
			++r.skipped;
		}
	}
	return r;
}

// ---- OverridingReader --------------------------------------------------------------------------------

bool OverridingReader::overrides(std::string_view utf8) const {
	const auto table = overrides_.phrase_table();
	if (!table || table->entries.empty()) return false;
	const std::u32string text = fold_width(utf8);
	const Overrides::PhraseTable::Entry* e = nullptr;
	for (size_t i = 0; i < text.size(); ++i)
		if (table->match(text, i, &e)) return true;
	return false;
}

std::vector<Morpheme> OverridingReader::analyze(std::string_view utf8) const {
	const auto table = overrides_.phrase_table();
	if (!table || table->entries.empty()) return inner_.analyze(utf8);

	const std::u32string text = fold_width(utf8);
	std::vector<Morpheme> out;
	size_t gap = 0;
	auto flush = [&](size_t end) {
		if (end > gap) {
			auto m = inner_.analyze(u32_to_utf8(std::u32string_view(text).substr(gap, end - gap)));
			out.insert(out.end(), std::make_move_iterator(m.begin()), std::make_move_iterator(m.end()));
		}
	};
	for (size_t i = 0; i < text.size();) {
		const Overrides::PhraseTable::Entry* e = nullptr;
		const size_t n = table->match(text, i, &e);
		if (!n) {
			++i;
			continue;
		}
		flush(i);
		Morpheme m;
		m.surface = u32_to_utf8(std::u32string_view(text).substr(i, n));
		m.reading = e->reading;
		m.pronunciation = e->reading;
		m.overridden = true;
		out.push_back(std::move(m));
		i += n;
		gap = i;
	}
	flush(text.size());
	return out;
}

} // namespace jpnorm
