#pragma once

#include <string>
#include <string_view>

namespace jpnorm {

// NFKC (halfwidth kana, fullwidth ASCII, compatibility forms), then lowercase, then
// katakana -> hiragana (ヷヸヹヺ expand to ゔ + small vowel; ヽヾ -> ゝゞ). ー is kept.
std::u32string fold(std::string_view utf8);

// The two halves of fold(): NFKC + lowercase (what the morphological analyzer is given, since it
// needs the original katakana), and katakana -> hiragana.
std::u32string fold_width(std::string_view utf8);
std::u32string to_hiragana(std::u32string_view text);

// Kana or kanji present, i.e. worth sending to the morphological analyzer.
bool has_japanese(std::u32string_view text);

// Letters and digits of any script. Spaces, punctuation, symbols, emoji and
// standalone combining marks are not.
bool is_word_char(char32_t c);

// Characters the kana -> romaji converter handles: hiragana, ゝゞ and ー.
bool is_kana(char32_t c);

bool is_space(char32_t c);

// Latin letter with diacritics -> base ASCII letter (ō -> o, é -> e). Returns 0 if there is none.
char32_t latin_base_letter(char32_t c);

} // namespace jpnorm
