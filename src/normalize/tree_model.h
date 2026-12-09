#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace jpnorm {

// The grouping behind the Album List tree, without any UI.
//
// Every track contributes one or more *paths* (a multi-value field expanded with %<field>%
// gives one path per value). A path is the view pattern's output split on '|':
// "YOASOBI|THE BOOK|01. 夜に駆ける" -> three levels.
//
// All paths are sorted once (natural, case-insensitive, per level). Every tree node is then a
// contiguous run of that sorted list whose paths share the same first `depth` levels, so
// children are found lazily by scanning the node's run, and the tracks of any node come out
// already in view order.
class TreeModel {
public:
	struct Entry {
		uint32_t item;                  // caller's track id
		std::vector<std::string> path;  // at least one level
	};

	struct Node {
		uint32_t begin = 0, end = 0; // run of sorted entries
		uint32_t depth = 0;          // number of levels shared by the run (0 = root)
		std::string_view label;      // level depth-1 of the first entry ("" for the root)
		bool has_children = false;
	};

	void build(std::vector<Entry> entries);
	void clear() { entries_.clear(); }

	Node root() const;
	std::vector<Node> children(const Node& node) const;

	// Tracks under `node`, in view order, each once (a multi-value track can appear in many paths).
	std::vector<uint32_t> items(const Node& node) const;
	size_t item_count(const Node& node) const;

	size_t entry_count() const { return entries_.size(); }

	// The comparison used for sorting and grouping: natural order ("2" before "10"),
	// case-insensitive, using the user's locale.
	static int compare(std::string_view a, std::string_view b);

	// Splits a formatted view pattern into levels. Empty levels become "?", like Album List.
	static std::vector<std::string> split_levels(std::string_view formatted, std::string_view separator = "|");

	// A '|' typed in a view pattern separates levels; a '|' in a tag value (an album named
	// "||:Caesura of Despair") must not. mark_levels() replaces each unquoted '|' of the pattern
	// with kLevelMark (U+E000, private use) before formatting; the output is then split with
	// split_levels(formatted, kLevelMark).
	static constexpr std::string_view kLevelMark = "\xEE\x80\x80";
	static std::string mark_levels(std::string_view pattern);

private:
	struct Sorted {
		uint32_t item;
		std::vector<std::string> path;
		std::vector<std::wstring> wpath; // for compare()
	};
	bool has_children(uint32_t begin, uint32_t end, uint32_t depth) const;
	std::vector<Sorted> entries_;
};

// A view pattern ("%<artist>%|%album%|%title%") prepared for multi-value expansion.
// %<field>% means "one tree path per value of field", as in Album List. foobar2000's titleformat
// does not know that syntax, so the panel asks expand() for a concrete pattern per combination of
// value indices, where each %<field>% becomes $meta(name,index).
struct ViewPattern {
	std::string pattern;
	std::vector<std::string> fields; // distinct %<field>% names, lower-case, in order of appearance

	static ViewPattern parse(std::string_view pattern);

	// meta_names[i] is the tag actually read for fields[i] (lets "album artist" fall back to
	// "artist"); indices[i] is the value index for fields[i].
	std::string expand(const std::vector<std::string>& meta_names, const std::vector<size_t>& indices) const;
};

} // namespace jpnorm
