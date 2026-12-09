#pragma once

#include <string>
#include <string_view>

namespace jpnorm {

// Decides whether a filter string is meant for foobar2000's own query syntax rather than our
// Japanese matcher, the way Album List power users type it:
//   - a leading '=' forces query syntax (the '=' is stripped): "=%genre% IS rock"
//   - an upper-case operator word as a whole token: HAS, IS, AND, OR, NOT, MISSING, PRESENT,
//     EQUAL, GREATER, LESS, AFTER, BEFORE, SINCE, DURING
// Lower-case words never trigger it, so a title like "rock and roll" stays a normal search.
// Returns true and sets `query` to the text to hand to search_filter_manager.
bool fb2k_query_syntax(std::string_view filter, std::string& query);

} // namespace jpnorm
