#include "tree_model.h"

#include "text_util.h"

#include <algorithm>
#include <unordered_set>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace jpnorm {

namespace {

constexpr DWORD kCompareFlags = NORM_IGNORECASE | SORT_DIGITSASNUMBERS | NORM_LINGUISTIC_CASING;

int compare_wide(const std::wstring& a, const std::wstring& b) {
	const int r = CompareStringEx(LOCALE_NAME_USER_DEFAULT, kCompareFlags, a.data(), (int)a.size(), b.data(), (int)b.size(), nullptr, nullptr, 0);
	if (r == 0) return a.compare(b); // invalid flags on a very old system: fall back to ordinal
	return r - CSTR_EQUAL;
}

int compare_paths(const std::vector<std::wstring>& a, const std::vector<std::wstring>& b) {
	const size_t n = std::min(a.size(), b.size());
	for (size_t i = 0; i < n; ++i) {
		if (const int c = compare_wide(a[i], b[i])) return c;
	}
	return a.size() < b.size() ? -1 : a.size() > b.size() ? 1 : 0;
}

} // namespace

int TreeModel::compare(std::string_view a, std::string_view b) {
	return compare_wide(utf8_to_wide(a), utf8_to_wide(b));
}

std::vector<std::string> TreeModel::split_levels(std::string_view formatted, std::string_view separator) {
	std::vector<std::string> out;
	size_t start = 0;
	for (;;) {
		const size_t bar = formatted.find(separator, start);
		std::string level(formatted.substr(start, bar == std::string_view::npos ? std::string_view::npos : bar - start));
		out.push_back(level.empty() ? "?" : std::move(level));
		if (bar == std::string_view::npos) break;
		start = bar + separator.size();
	}
	return out;
}

std::string TreeModel::mark_levels(std::string_view pattern) {
	std::string out;
	out.reserve(pattern.size() + 8);
	bool quoted = false;
	for (char c : pattern) {
		if (c == '\'') quoted = !quoted;
		if (c == '|' && !quoted) out += kLevelMark;
		else out.push_back(c);
	}
	return out;
}

void TreeModel::build(std::vector<Entry> entries) {
	entries_.clear();
	entries_.reserve(entries.size());
	for (auto& e : entries) {
		if (e.path.empty()) e.path.push_back("?");
		Sorted s{ e.item, std::move(e.path), {} };
		s.wpath.reserve(s.path.size());
		for (const auto& level : s.path) s.wpath.push_back(utf8_to_wide(level));
		entries_.push_back(std::move(s));
	}
	std::stable_sort(entries_.begin(), entries_.end(), [](const Sorted& a, const Sorted& b) {
		return compare_paths(a.wpath, b.wpath) < 0;
	});
}

bool TreeModel::has_children(uint32_t begin, uint32_t end, uint32_t depth) const {
	for (uint32_t i = begin; i < end; ++i) {
		if (entries_[i].path.size() > depth) return true;
	}
	return false;
}

TreeModel::Node TreeModel::root() const {
	Node n;
	n.begin = 0;
	n.end = (uint32_t)entries_.size();
	n.depth = 0;
	n.has_children = n.end > 0;
	return n;
}

std::vector<TreeModel::Node> TreeModel::children(const Node& node) const {
	std::vector<Node> out;
	const uint32_t d = node.depth;
	uint32_t i = node.begin;
	// Entries whose path ends at this node sort first in its run; they have no child node.
	while (i < node.end && entries_[i].path.size() <= d) ++i;
	while (i < node.end) {
		uint32_t j = i + 1;
		while (j < node.end && compare_wide(entries_[j].wpath[d], entries_[i].wpath[d]) == 0) ++j;
		Node c;
		c.begin = i;
		c.end = j;
		c.depth = d + 1;
		c.label = entries_[i].path[d];
		c.has_children = has_children(i, j, d + 1);
		out.push_back(c);
		i = j;
	}
	return out;
}

std::vector<uint32_t> TreeModel::items(const Node& node) const {
	std::vector<uint32_t> out;
	out.reserve(node.end - node.begin);
	std::unordered_set<uint32_t> seen;
	for (uint32_t i = node.begin; i < node.end; ++i) {
		if (seen.insert(entries_[i].item).second) out.push_back(entries_[i].item);
	}
	return out;
}

size_t TreeModel::item_count(const Node& node) const {
	// Fast path: most runs have no multi-value duplicates, but we cannot know without checking.
	std::unordered_set<uint32_t> seen;
	seen.reserve(node.end - node.begin);
	for (uint32_t i = node.begin; i < node.end; ++i) seen.insert(entries_[i].item);
	return seen.size();
}

namespace {

// Finds the next %<name>% at or after `from`. Returns npos if none.
size_t find_multi(std::string_view p, size_t from, size_t& end, std::string_view& name) {
	for (size_t i = p.find("%<", from); i != std::string_view::npos; i = p.find("%<", i + 1)) {
		const size_t close = p.find(">%", i + 2);
		if (close == std::string_view::npos) return std::string_view::npos;
		const std::string_view n = p.substr(i + 2, close - i - 2);
		if (n.empty() || n.find_first_of("%<>|") != std::string_view::npos) continue;
		end = close + 2;
		name = n;
		return i;
	}
	return std::string_view::npos;
}

std::string ascii_lower(std::string_view s) {
	std::string out(s);
	for (char& ch : out)
		if (ch >= 'A' && ch <= 'Z') ch = char(ch - 'A' + 'a');
	return out;
}

} // namespace

ViewPattern ViewPattern::parse(std::string_view pattern) {
	ViewPattern v;
	v.pattern = std::string(pattern);
	size_t pos = 0, end = 0;
	std::string_view name;
	while ((pos = find_multi(pattern, pos, end, name)) != std::string_view::npos) {
		const std::string lower = ascii_lower(name);
		if (std::find(v.fields.begin(), v.fields.end(), lower) == v.fields.end()) v.fields.push_back(lower);
		pos = end;
	}
	return v;
}

std::string ViewPattern::expand(const std::vector<std::string>& meta_names, const std::vector<size_t>& indices) const {
	std::string out;
	const std::string_view p = pattern;
	size_t pos = 0, last = 0, end = 0;
	std::string_view name;
	while ((pos = find_multi(p, pos, end, name)) != std::string_view::npos) {
		out.append(p.substr(last, pos - last));
		const size_t f = std::find(fields.begin(), fields.end(), ascii_lower(name)) - fields.begin();
		out += "$meta(";
		out += f < meta_names.size() ? meta_names[f] : fields[f];
		out += ',';
		out += std::to_string(f < indices.size() ? indices[f] : 0);
		out += ')';
		pos = last = end;
	}
	out.append(p.substr(last));
	return out;
}

} // namespace jpnorm
