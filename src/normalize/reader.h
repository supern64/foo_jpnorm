#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace jpnorm {

// One token from a morphological analyzer. All strings UTF-8.
struct Morpheme {
	std::string surface;
	// Katakana as the dictionary gives them; empty when the word is unknown.
	std::string reading;        // 読み: は -> ハ, 東京 -> トウキョウ
	std::string pronunciation;  // 発音: は (particle) -> ワ, 東京 -> トーキョー
	// Reading set by the user (a phrase override). It may be kana, romaji or a mix, and is used
	// even where a dictionary reading would not be (Latin or symbol surfaces).
	bool overridden = false;
};

// Splits text into words and supplies readings. Implementations must be safe to call from
// several threads at once.
class Reader {
public:
	virtual ~Reader() = default;
	virtual std::vector<Morpheme> analyze(std::string_view utf8) const = 0;
	// True if analyze() would apply a user override to this text. The normalizer only analyzes
	// text with kana or kanji, unless this says an override (say, on a Latin name) applies.
	virtual bool overrides(std::string_view utf8) const { (void)utf8; return false; }
};

} // namespace jpnorm
