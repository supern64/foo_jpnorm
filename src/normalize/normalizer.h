#pragma once

#include "options.h"
#include "reader.h"

#include <string>
#include <string_view>
#include <vector>

namespace jpnorm {

// Search keys for one field value (one tag value of one track). All keys are UTF-8.
struct FieldKeys {
	// Folded text with spaces and punctuation removed: matches typed kanji / kana / Latin literally.
	std::string raw;
	// Loose romaji keys, duplicates removed. For each of the reading and the pronunciation
	// (they differ for は=wa, へ=e, 東京=トーキョー) there is a *segment* key, canonicalized word
	// by word, so a query starting at a word still matches after long vowels collapse across
	// words, and a *whole* key, canonicalized in one go, so a query typed across words matches.
	std::vector<std::string> romaji;
};

// One whitespace-separated word of the user's query.
struct QueryToken {
	std::string raw;
	std::vector<std::string> romaji; // reading and pronunciation variants
	bool empty() const { return raw.empty() && romaji.empty(); }
};

// `reader` (optional) splits Japanese text into words and supplies kanji readings. Without it,
// kanji only match literally and a run of kana counts as one word.
FieldKeys make_field_keys(std::string_view utf8, const Options& opt = {}, const Reader* reader = nullptr);

// Splits on whitespace; tokens that are only punctuation are dropped.
std::vector<QueryToken> make_query(std::string_view utf8, const Options& opt = {}, const Reader* reader = nullptr);

// Substring match of a token against one field.
bool token_matches(const QueryToken& token, const FieldKeys& field);

// Every token must match at least one of the fields (AND across tokens). An empty query matches.
bool query_matches(const std::vector<QueryToken>& query, const std::vector<FieldKeys>& fields);

} // namespace jpnorm
