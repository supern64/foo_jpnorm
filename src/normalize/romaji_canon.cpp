#include "romaji_canon.h"

#include <string_view>

namespace jpnorm {

namespace {

bool is_vowel(char c) { return c == 'a' || c == 'i' || c == 'u' || c == 'e' || c == 'o'; }

void replace_all(std::string& s, std::string_view from, std::string_view to) {
	if (s.find(from) == std::string::npos) return;
	std::string out;
	out.reserve(s.size());
	size_t pos = 0;
	for (size_t hit; (hit = s.find(from, pos)) != std::string::npos; pos = hit + from.size()) {
		out.append(s, pos, hit - pos);
		out.append(to);
	}
	out.append(s, pos, std::string::npos);
	s = std::move(out);
}

// "oh" + (consonant | end | non-letter) -> "o"   (tohkyoh -> tokyo, ohno -> ono, but oha stays)
void oh_to_o(std::string& s) {
	std::string out;
	out.reserve(s.size());
	for (size_t i = 0; i < s.size(); ++i) {
		out.push_back(s[i]);
		if (s[i] == 'o' && i + 1 < s.size() && s[i + 1] == 'h') {
			const bool next_is_vowel_or_y = i + 2 < s.size() && (is_vowel(s[i + 2]) || s[i + 2] == 'y');
			if (!next_is_vowel_or_y) ++i; // drop the h
		}
	}
	s = std::move(out);
}

// m before b/m/p -> n   (shimbun -> shinbun, samma -> sanma)
void m_to_n(std::string& s) {
	for (size_t i = 0; i + 1 < s.size(); ++i) {
		if (s[i] == 'm' && (s[i + 1] == 'b' || s[i + 1] == 'm' || s[i + 1] == 'p')) s[i] = 'n';
	}
}

void collapse_runs(std::string& s, char c) {
	std::string out;
	out.reserve(s.size());
	for (char ch : s) {
		if (ch == c && !out.empty() && out.back() == c) continue;
		out.push_back(ch);
	}
	s = std::move(out);
}

void collapse_long_vowels(std::string& s, bool ei_as_e) {
	std::string out;
	out.reserve(s.size());
	for (char ch : s) {
		if (!out.empty() && is_vowel(ch)) {
			const char prev = out.back();
			if (prev == ch || (prev == 'o' && ch == 'u') || (ei_as_e && prev == 'e' && ch == 'i')) continue;
		}
		out.push_back(ch);
	}
	s = std::move(out);
}

} // namespace

std::string canonicalize(std::string s, const Options& opt) {
	if (opt.long_vowels) oh_to_o(s);

	if (opt.romaji_systems) {
		// Order matters: longer / more specific patterns first.
		replace_all(s, "tch", "tty");
		replace_all(s, "cch", "tty");
		replace_all(s, "tsu", "tu");
		replace_all(s, "ts", "t");
		replace_all(s, "dzu", "zu");
		replace_all(s, "sh", "sy");
		replace_all(s, "ch", "ty");
		replace_all(s, "cy", "ty");
		replace_all(s, "j", "zy");
		replace_all(s, "syi", "si");
		replace_all(s, "tyi", "ti");
		replace_all(s, "zyi", "zi");
		collapse_runs(s, 'y');        // jya -> zyya -> zya
		replace_all(s, "di", "zi");
		replace_all(s, "du", "zu");
		replace_all(s, "f", "h");
		replace_all(s, "c", "k");
		replace_all(s, "q", "k");
		m_to_n(s);
	}
	if (opt.v_as_b) replace_all(s, "v", "b");
	if (opt.wo_as_o) replace_all(s, "wo", "o");
	if (opt.collapse_n) collapse_runs(s, 'n');
	if (opt.long_vowels) collapse_long_vowels(s, opt.ei_as_e);
	return s;
}

} // namespace jpnorm
