#pragma once

#include <string>
#include <string_view>

namespace jpnorm {

// Japanese reading (hiragana) of a run of ASCII digits, counted the Sino-Japanese way:
//   3 -> さん, 10 -> じゅう, 300 -> さんびゃく, 2020 -> にせんにじゅう, 8000 -> はっせん,
//   10000 -> いちまん
// Runs with a leading zero ("01") or longer than 12 digits are read digit by digit. Readings
// that change with the counter that follows (いっぽん, さんぼん) are not produced.
std::u32string number_reading(std::u32string_view digits);

// Copies `text` to `out` with every run of ASCII digits replaced by its reading. Returns false
// (and leaves `out` alone) if the text has no digits.
bool expand_numbers(std::u32string_view text, std::u32string& out);

} // namespace jpnorm
