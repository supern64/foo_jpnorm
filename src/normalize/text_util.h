#pragma once

#include <string>
#include <string_view>

// Encoding conversions. Invalid input is replaced with U+FFFD rather than failing.
namespace jpnorm {

std::wstring utf8_to_wide(std::string_view s);
std::string wide_to_utf8(std::wstring_view s);
std::u32string wide_to_u32(std::wstring_view s);
std::wstring u32_to_wide(std::u32string_view s);
std::u32string utf8_to_u32(std::string_view s);
std::string u32_to_utf8(std::u32string_view s);
void append_utf8(std::string& out, char32_t c);

} // namespace jpnorm
