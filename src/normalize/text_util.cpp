#include "text_util.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace jpnorm {

std::wstring utf8_to_wide(std::string_view s) {
	if (s.empty()) return {};
	const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
	std::wstring out(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n);
	return out;
}

std::string wide_to_utf8(std::wstring_view s) {
	if (s.empty()) return {};
	const int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
	std::string out(n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
	return out;
}

std::u32string wide_to_u32(std::wstring_view s) {
	std::u32string out;
	out.reserve(s.size());
	for (size_t i = 0; i < s.size(); ++i) {
		const char32_t c = s[i];
		if (c >= 0xD800 && c <= 0xDBFF && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] <= 0xDFFF) {
			out.push_back(0x10000 + ((c - 0xD800) << 10) + (s[i + 1] - 0xDC00));
			++i;
		} else if (c >= 0xD800 && c <= 0xDFFF) {
			out.push_back(0xFFFD);
		} else {
			out.push_back(c);
		}
	}
	return out;
}

std::wstring u32_to_wide(std::u32string_view s) {
	std::wstring out;
	out.reserve(s.size());
	for (char32_t c : s) {
		if (c >= 0x10000 && c <= 0x10FFFF) {
			c -= 0x10000;
			out.push_back((wchar_t)(0xD800 + (c >> 10)));
			out.push_back((wchar_t)(0xDC00 + (c & 0x3FF)));
		} else if (c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) {
			out.push_back(0xFFFD);
		} else {
			out.push_back((wchar_t)c);
		}
	}
	return out;
}

std::u32string utf8_to_u32(std::string_view s) { return wide_to_u32(utf8_to_wide(s)); }

void append_utf8(std::string& out, char32_t c) {
	if (c < 0x80) {
		out.push_back((char)c);
	} else if (c < 0x800) {
		out.push_back((char)(0xC0 | (c >> 6)));
		out.push_back((char)(0x80 | (c & 0x3F)));
	} else if (c < 0x10000) {
		out.push_back((char)(0xE0 | (c >> 12)));
		out.push_back((char)(0x80 | ((c >> 6) & 0x3F)));
		out.push_back((char)(0x80 | (c & 0x3F)));
	} else {
		out.push_back((char)(0xF0 | (c >> 18)));
		out.push_back((char)(0x80 | ((c >> 12) & 0x3F)));
		out.push_back((char)(0x80 | ((c >> 6) & 0x3F)));
		out.push_back((char)(0x80 | (c & 0x3F)));
	}
}

std::string u32_to_utf8(std::u32string_view s) {
	std::string out;
	out.reserve(s.size());
	for (char32_t c : s) append_utf8(out, c);
	return out;
}

} // namespace jpnorm
