#pragma once

#include "options.h"

#include <string>

namespace jpnorm {

// Rewrites lowercase romaji (from kana_to_romaji or typed by the user) into the loose canonical
// key. Works on UTF-8: only ASCII bytes are rewritten, so other scripts pass through untouched
// and act as word boundaries. Input must already have separators removed.
//   toukyou, tokyo, tohkyoh -> tokyo;  shimbun, sinbun -> sinbun;  matcha, maccha -> mattya
std::string canonicalize(std::string s, const Options& opt = {});

} // namespace jpnorm
