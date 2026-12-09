#include "normalizer.h"

#include "fold.h"
#include "kana_romaji.h"
#include "numbers.h"
#include "romaji_canon.h"
#include "text_util.h"

#include <algorithm>

namespace jpnorm {

namespace {

// Romaji for one run of word characters of a single class (kana, or everything else).
std::string segment_romaji(std::u32string_view seg, bool kana) {
	if (kana) return kana_to_romaji(seg);
	std::string out;
	for (char32_t c : seg) {
		const char32_t base = latin_base_letter(c);
		append_utf8(out, base ? base : c);
	}
	return out;
}

// Splits hiragana-folded text into segments at separators (dropped) and at kana / non-kana
// boundaries, appending each segment's romaji to `out`. Also appends word characters to `raw`.
void romaji_segments(std::u32string_view folded, std::vector<std::string>& out, std::string* raw = nullptr) {
	std::u32string cur;
	bool cur_kana = false;
	auto flush = [&] {
		if (!cur.empty()) out.push_back(segment_romaji(cur, cur_kana));
		cur.clear();
	};
	for (char32_t c : folded) {
		if (!is_word_char(c)) {
			flush();
			continue;
		}
		if (raw) append_utf8(*raw, c);
		const bool k = is_kana(c);
		if (!cur.empty() && k != cur_kana) flush();
		cur_kana = k;
		cur.push_back(c);
	}
	flush();
}

// Romaji segments of width-folded text, one list per reading variant.
// Without a reader (or without Japanese) there is one list, built from the surface text.
// With one there are two: from readings (読み) and from pronunciations (発音).
std::vector<std::vector<std::string>> variant_segments(const std::u32string& width_folded, const Reader* reader) {
	if (!reader || (!has_japanese(width_folded) && !reader->overrides(u32_to_utf8(width_folded)))) {
		std::vector<std::string> segs;
		romaji_segments(to_hiragana(width_folded), segs);
		return { std::move(segs) };
	}

	// A word can end in っ (まっ|ちゃ); the doubling belongs to the next word's first consonant,
	// so a trailing っ is carried over instead of being dropped at the word boundary.
	struct Variant {
		std::vector<std::string> segs;
		bool carry_sokuon = false;
		void add_kana(std::u32string kana) {
			if (carry_sokuon) kana.insert(kana.begin(), U'っ');
			carry_sokuon = !kana.empty() && kana.back() == U'っ';
			segs.push_back(kana_to_romaji(kana));
		}
		void add_surface(const std::u32string& hira) {
			carry_sokuon = false;
			romaji_segments(hira, segs);
		}
	};

	Variant by_reading, by_pron;
	for (const Morpheme& m : reader->analyze(u32_to_utf8(width_folded))) {
		const std::u32string surface = to_hiragana(utf8_to_u32(m.surface));
		const bool kana_only = !surface.empty() && std::all_of(surface.begin(), surface.end(), is_kana);
		// Use the dictionary reading only for Japanese words: IPADIC also has readings for
		// symbols and fullwidth Latin (Ａ -> エー), which must keep matching as typed.
		if (m.overridden) {
			const std::u32string reading = to_hiragana(fold_width(m.reading));
			if (!reading.empty() && std::all_of(reading.begin(), reading.end(), is_kana)) {
				by_reading.add_kana(reading);
				by_pron.add_kana(reading);
			} else {
				by_reading.add_surface(reading); // romaji or mixed: matched as written
				by_pron.add_surface(reading);
			}
		} else if (!m.reading.empty() && has_japanese(surface)) {
			by_reading.add_kana(to_hiragana(utf8_to_u32(m.reading)));
			by_pron.add_kana(to_hiragana(utf8_to_u32(m.pronunciation.empty() ? m.reading : m.pronunciation)));
		} else if (kana_only) {
			by_reading.add_kana(surface); // unknown kana word
			by_pron.add_kana(surface);
		} else {
			by_reading.add_surface(surface);
			by_pron.add_surface(surface);
		}
	}
	return { std::move(by_reading.segs), std::move(by_pron.segs) };
}

void add_unique(std::vector<std::string>& keys, std::string key) {
	if (!key.empty() && std::find(keys.begin(), keys.end(), key) == keys.end()) keys.push_back(std::move(key));
}

} // namespace

FieldKeys make_field_keys(std::string_view utf8, const Options& opt, const Reader* reader) {
	FieldKeys keys;
	const std::u32string width_folded = fold_width(utf8);

	std::vector<std::string> ignored;
	romaji_segments(to_hiragana(width_folded), ignored, &keys.raw);

	auto add_variants = [&](const std::u32string& text) {
		for (const auto& segs : variant_segments(text, reader)) {
			std::string per_segment, whole;
			for (const auto& s : segs) {
				per_segment += canonicalize(s, opt);
				whole += s;
			}
			add_unique(keys.romaji, std::move(per_segment));
			add_unique(keys.romaji, canonicalize(std::move(whole), opt));
		}
	};
	add_variants(width_folded);
	// Digits also match their Japanese reading: 3枚目 is found by さんまいめ / sanmaime.
	if (std::u32string spelled; expand_numbers(width_folded, spelled)) add_variants(spelled);
	return keys;
}

std::vector<QueryToken> make_query(std::string_view utf8, const Options& opt, const Reader* reader) {
	std::vector<QueryToken> tokens;
	const std::u32string width_folded = fold_width(utf8);

	size_t i = 0;
	while (i < width_folded.size()) {
		while (i < width_folded.size() && is_space(width_folded[i])) ++i;
		size_t j = i;
		while (j < width_folded.size() && !is_space(width_folded[j])) ++j;
		if (j > i) {
			const std::u32string word = width_folded.substr(i, j - i);
			QueryToken t;
			std::vector<std::string> ignored;
			romaji_segments(to_hiragana(word), ignored, &t.raw);
			// Digits in the query are not spelled out (only in fields): a query like "4" would
			// otherwise also find every "yon" (米津).
			for (const auto& segs : variant_segments(word, reader)) {
				std::string joined;
				for (const auto& s : segs) joined += s;
				add_unique(t.romaji, canonicalize(std::move(joined), opt));
			}
			if (!t.empty()) tokens.push_back(std::move(t));
		}
		i = j;
	}
	return tokens;
}

bool token_matches(const QueryToken& token, const FieldKeys& field) {
	if (!token.raw.empty() && field.raw.find(token.raw) != std::string::npos) return true;
	for (const auto& q : token.romaji) {
		for (const auto& k : field.romaji) {
			if (k.find(q) != std::string::npos) return true;
		}
	}
	return false;
}

bool query_matches(const std::vector<QueryToken>& query, const std::vector<FieldKeys>& fields) {
	for (const auto& t : query) {
		bool any = false;
		for (const auto& f : fields) {
			if (token_matches(t, f)) { any = true; break; }
		}
		if (!any) return false;
	}
	return true;
}

} // namespace jpnorm
