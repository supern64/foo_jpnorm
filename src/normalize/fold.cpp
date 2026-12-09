#include "fold.h"
#include "text_util.h"

#include <array>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#pragma comment(lib, "normaliz.lib")

namespace jpnorm {

namespace {

std::wstring normalize(NORM_FORM form, const std::wstring& s) {
	if (s.empty()) return s;
	int cap = NormalizeString(form, s.data(), (int)s.size(), nullptr, 0);
	for (int attempt = 0; attempt < 4 && cap > 0; ++attempt) {
		std::wstring out(cap, L'\0');
		const int n = NormalizeString(form, s.data(), (int)s.size(), out.data(), cap);
		if (n > 0) {
			out.resize(n);
			return out;
		}
		if (GetLastError() != ERROR_INSUFFICIENT_BUFFER) break;
		cap = -n; // negative return is the new size estimate
	}
	return s; // invalid input: keep as-is
}

void lowercase(std::wstring& s) {
	if (s.empty()) return;
	const int n = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr, 0);
	if (n <= 0) return;
	std::wstring out(n, L'\0');
	if (LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr, 0) > 0) s = std::move(out);
}

} // namespace

std::u32string fold(std::string_view utf8) { return to_hiragana(fold_width(utf8)); }

std::u32string fold_width(std::string_view utf8) {
	std::wstring w = normalize(NormalizationKC, utf8_to_wide(utf8));
	lowercase(w);
	return wide_to_u32(w);
}

bool has_japanese(std::u32string_view text) {
	for (char32_t c : text) {
		if ((c >= 0x3041 && c <= 0x30FF) ||   // hiragana, katakana
			(c >= 0x3400 && c <= 0x9FFF) ||   // CJK ideographs (+ extension A)
			(c >= 0xF900 && c <= 0xFAFF) ||   // compatibility ideographs
			(c >= 0x20000 && c <= 0x3FFFF) || // extensions B..
			c == 0x3005 || c == 0x3006)       // 々 〆
			return true;
	}
	return false;
}

std::u32string to_hiragana(std::u32string_view u) {
	std::u32string out;
	out.reserve(u.size());
	for (char32_t c : u) {
		if (c >= 0x30A1 && c <= 0x30F6) {
			out.push_back(c - 0x60);
		} else if (c >= 0x30F7 && c <= 0x30FA) { // ヷヸヹヺ
			static constexpr char32_t small[] = { 0x3041, 0x3043, 0x3047, 0x3049 };
			out.push_back(0x3094);
			out.push_back(small[c - 0x30F7]);
		} else if (c == 0x30FD || c == 0x30FE) { // ヽヾ
			out.push_back(c - 0x60);
		} else {
			out.push_back(c);
		}
	}
	return out;
}

bool is_kana(char32_t c) {
	return (c >= 0x3041 && c <= 0x3096) || c == 0x309D || c == 0x309E || c == 0x30FC;
}

bool is_space(char32_t c) {
	return c <= 0x20 || c == 0x85 || c == 0xA0 || c == 0x1680 || (c >= 0x2000 && c <= 0x200B) ||
		c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

bool is_word_char(char32_t c) {
	if (c < 0x80) return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
	if (c < 0xC0) return false;                    // Latin-1 punctuation and symbols
	if (c == 0xD7 || c == 0xF7) return false;      // × ÷
	if (c >= 0x02B0 && c <= 0x036F) return false;  // modifier letters, combining marks
	if (c >= 0x2000 && c <= 0x2BFF) return false;  // punctuation, symbols, arrows, shapes, dingbats
	if (c >= 0x2E00 && c <= 0x2E7F) return false;  // supplemental punctuation
	if (c >= 0x3000 && c <= 0x303F) return c == 0x3005 || c == 0x3006 || c == 0x3007; // keep 々〆〇
	if (c >= 0x3099 && c <= 0x309C) return false;  // standalone (semi-)voiced sound marks
	if (c == 0x30A0 || c == 0x30FB) return false;  // ゠ ・
	if (c >= 0xFE00 && c <= 0xFE0F) return false;  // variation selectors
	if (c >= 0xFE10 && c <= 0xFE6F) return false;  // vertical / small form punctuation
	if (c >= 0xFF00 && c <= 0xFF0F) return false;  // fullwidth punctuation NFKC left alone
	if (c >= 0x1F000 && c <= 0x1FAFF) return false; // emoji, pictographs
	if (c >= 0xE0000) return false;                // tags, variation selectors supplement, private use
	return true;
}

char32_t latin_base_letter(char32_t c) {
	struct Range { char32_t first, last; };
	static constexpr Range ranges[] = { { 0xC0, 0x24F }, { 0x1E00, 0x1EFF } };
	static const auto table = [] {
		std::array<char, (0x24F - 0xC0 + 1) + (0x1EFF - 0x1E00 + 1)> t{};
		size_t i = 0;
		for (const auto& r : ranges) {
			for (char32_t ch = r.first; ch <= r.last; ++ch, ++i) {
				const std::wstring d = normalize(NormalizationD, std::wstring(1, (wchar_t)ch));
				t[i] = (!d.empty() && d[0] < 0x80) ? (char)d[0] : 0;
			}
		}
		return t;
	}();

	size_t base = 0;
	for (const auto& r : ranges) {
		if (c >= r.first && c <= r.last) return (char32_t)(unsigned char)table[base + (c - r.first)];
		base += r.last - r.first + 1;
	}
	return 0;
}

} // namespace jpnorm
