#include "query_syntax.h"

#include <algorithm>
#include <iterator>

namespace jpnorm {

namespace {

constexpr std::string_view kOperators[] = {
	"HAS", "IS", "AND", "OR", "NOT", "MISSING", "PRESENT",
	"EQUAL", "GREATER", "LESS", "AFTER", "BEFORE", "SINCE", "DURING",
};

bool is_ascii_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

std::string_view trim(std::string_view s) {
	while (!s.empty() && is_ascii_space(s.front())) s.remove_prefix(1);
	while (!s.empty() && is_ascii_space(s.back())) s.remove_suffix(1);
	return s;
}

} // namespace

bool fb2k_query_syntax(std::string_view filter, std::string& query) {
	const std::string_view f = trim(filter);
	if (!f.empty() && f.front() == '=') {
		query = std::string(trim(f.substr(1)));
		return !query.empty();
	}
	// Tokens are split on spaces and parentheses, so "(%artist% HAS x)" is recognized.
	size_t i = 0;
	while (i < f.size()) {
		while (i < f.size() && (is_ascii_space(f[i]) || f[i] == '(' || f[i] == ')')) ++i;
		size_t j = i;
		while (j < f.size() && !is_ascii_space(f[j]) && f[j] != '(' && f[j] != ')') ++j;
		const std::string_view tok = f.substr(i, j - i);
		if (!tok.empty() && std::find(std::begin(kOperators), std::end(kOperators), tok) != std::end(kOperators)) {
			query = std::string(f);
			return true;
		}
		i = j;
	}
	return false;
}

} // namespace jpnorm
