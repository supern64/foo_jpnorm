#include "kana_romaji.h"

#include <vector>

namespace jpnorm {

namespace {

// U+3041 .. U+3096. Small kana map to their standalone reading; っ (U+3063) is handled separately.
constexpr const char* kTable[] = {
	"a",  "a",  "i",  "i",  "u",  "u",  "e",  "e",  "o",  "o",   // ぁあぃいぅうぇえぉお
	"ka", "ga", "ki", "gi", "ku", "gu", "ke", "ge", "ko", "go",   // か..ご
	"sa", "za", "shi","ji", "su", "zu", "se", "ze", "so", "zo",   // さ..ぞ
	"ta", "da", "chi","ji", "",   "tsu","zu", "te", "de", "to", "do", // た だ ち ぢ っ つ づ て で と ど
	"na", "ni", "nu", "ne", "no",                                 // な..の
	"ha", "ba", "pa", "hi", "bi", "pi", "fu", "bu", "pu",          // は..ぷ
	"he", "be", "pe", "ho", "bo", "po",                           // へ..ぽ
	"ma", "mi", "mu", "me", "mo",                                 // ま..も
	"ya", "ya", "yu", "yu", "yo", "yo",                           // ゃやゅゆょよ
	"ra", "ri", "ru", "re", "ro",                                 // ら..ろ
	"wa", "wa", "i",  "e",  "wo", "n",                            // ゎわゐゑをん
	"vu", "ka", "ke",                                             // ゔゕゖ
};
static_assert(sizeof(kTable) / sizeof(kTable[0]) == 0x3096 - 0x3041 + 1);

constexpr char32_t kSokuon = 0x3063;  // っ
constexpr char32_t kChoon = 0x30FC;   // ー
constexpr char32_t kIter = 0x309D;    // ゝ
constexpr char32_t kIterVoiced = 0x309E; // ゞ

bool is_vowel(char c) { return c == 'a' || c == 'i' || c == 'u' || c == 'e' || c == 'o'; }

bool is_small_y(char32_t c) { return c == 0x3083 || c == 0x3085 || c == 0x3087; }
bool is_small_vowel(char32_t c) { return c == 0x3041 || c == 0x3043 || c == 0x3045 || c == 0x3047 || c == 0x3049; }
constexpr char32_t kSmallWa = 0x308E;

// か(304B)..ぢ(3062): unvoiced at odd offsets; つ て と; は ひ ふ へ ほ (+1 voiced, +2 semi-voiced).
char32_t voiced(char32_t c) {
	if (c >= 0x304B && c <= 0x3061 && (c - 0x304B) % 2 == 0) return c + 1;
	if (c == 0x3064 || c == 0x3066 || c == 0x3068) return c + 1;
	if (c >= 0x306F && c <= 0x307B && (c - 0x306F) % 3 == 0) return c + 1;
	if (c == 0x3046) return 0x3094; // う -> ゔ
	return c;
}

bool ends_with(const std::string& s, const char* suffix) {
	const std::string_view sv(suffix);
	return s.size() >= sv.size() && s.compare(s.size() - sv.size(), sv.size(), sv) == 0;
}

} // namespace

std::string kana_to_romaji(std::u32string_view kana) {
	std::vector<std::string> syl;
	bool sokuon = false;
	char32_t last_kana = 0;

	auto push = [&](std::string r) {
		if (sokuon && !r.empty() && !is_vowel(r[0]) && r != "n") {
			r.insert(0, r.compare(0, 2, "ch") == 0 ? "t" : std::string(1, r[0]));
		}
		sokuon = false;
		syl.push_back(std::move(r));
	};

	for (char32_t c : kana) {
		if (c == kIter || c == kIterVoiced) {
			if (!last_kana) continue;
			c = (c == kIterVoiced) ? voiced(last_kana) : last_kana;
		}

		if (c == kSokuon) {
			sokuon = true;
			continue;
		}
		if (c == kChoon) {
			sokuon = false;
			if (!syl.empty() && !syl.back().empty() && is_vowel(syl.back().back())) syl.push_back(std::string(1, syl.back().back()));
			continue;
		}
		if (c < 0x3041 || c > 0x3096) continue;

		const char* r = kTable[c - 0x3041];
		std::string* prev = syl.empty() ? nullptr : &syl.back();

		if (is_small_y(c)) {
			// きゃ -> kya, しゃ -> sha, ちゃ -> cha, じゃ -> ja. Not after a bare い.
			if (prev && prev->size() > 1 && prev->back() == 'i') {
				std::string base = prev->substr(0, prev->size() - 1);
				const char v = r[1];
				if (ends_with(base, "sh") || ends_with(base, "ch") || ends_with(base, "j")) *prev = base + v;
				else *prev = base + "y" + v;
				continue;
			}
		} else if (is_small_vowel(c)) {
			// ふぁ -> fa, てぃ -> ti, ちぇ -> che, ゔぁ -> va, うぃ -> wi, いぇ -> ye; after a bare vowel it lengthens it.
			const char v = r[0];
			if (prev && !prev->empty() && is_vowel(prev->back())) {
				if (*prev == "u") { *prev = std::string("w") + v; continue; }
				if (*prev == "i" && v == 'e') { *prev = "ye"; continue; }
				if (prev->size() > 1) { *prev = prev->substr(0, prev->size() - 1) + v; continue; }
			}
		} else if (c == kSmallWa) {
			if (prev && prev->size() > 1 && prev->back() == 'u') { // くゎ -> kwa
				*prev = prev->substr(0, prev->size() - 1) + "wa";
				continue;
			}
		} else {
			last_kana = c;
		}
		push(r);
	}

	std::string out;
	for (const auto& s : syl) out += s;
	return out;
}

} // namespace jpnorm
