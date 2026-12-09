#pragma once

#include <string>
#include <string_view>

namespace jpnorm {

// Converts a run of folded kana (hiragana, ゝゞ, ー; see is_kana) to Hepburn-style romaji.
// The spelling only has to be *a* valid romanization: canonicalize() maps every system to one
// form afterwards. Characters that are not kana are skipped.
//   きゃ -> kya, しぇ -> she, ふぁ -> fa, うぃ -> wi, っち -> tchi, らー -> raa, いすゞ -> isuzu
std::string kana_to_romaji(std::u32string_view kana);

} // namespace jpnorm
