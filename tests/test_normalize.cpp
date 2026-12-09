#include "test.h"

#include "normalize/fold.h"
#include "normalize/kana_romaji.h"
#include "normalize/normalizer.h"
#include "normalize/numbers.h"
#include "normalize/romaji_canon.h"
#include "normalize/text_util.h"

#include <initializer_list>

using namespace jpnorm;

namespace {

bool matches(const char* query, const char* field, const Options& opt = {}) {
	return query_matches(make_query(query, opt), { make_field_keys(field, opt) });
}

std::string romaji(const char* kana) { return kana_to_romaji(fold(kana)); }

std::string key(const char* text) { return canonicalize(u32_to_utf8(fold(text))); }

// Every spelling in the group, typed as a query, finds every other spelling as a field value.
void check_group(std::initializer_list<const char*> group) {
	for (const char* q : group) {
		for (const char* f : group) {
			CHECK_MSG(matches(q, f), std::string("query \"") + q + "\" should match \"" + f + "\"");
		}
	}
}

void check_no_match(const char* query, const char* field) {
	CHECK_MSG(!matches(query, field), std::string("query \"") + query + "\" should NOT match \"" + field + "\"");
}

} // namespace

// ---- fold ----------------------------------------------------------------

TEST(fold_width_case_katakana) {
	CHECK_EQ(u32_to_utf8(fold("ｶﾞｷﾞ")), std::string("がぎ"));
	CHECK_EQ(u32_to_utf8(fold("ＡＢＣ１２３")), std::string("abc123"));
	CHECK_EQ(u32_to_utf8(fold("トーキョー")), std::string("とーきょー"));
	CHECK_EQ(u32_to_utf8(fold("ヴァ")), std::string("ゔぁ"));
	CHECK_EQ(u32_to_utf8(fold("ヷ")), std::string("ゔぁ"));
	CHECK_EQ(u32_to_utf8(fold("Ōsaka")), std::string("ōsaka"));
}

TEST(word_chars) {
	CHECK(is_word_char(U'a'));
	CHECK(is_word_char(U'あ'));
	CHECK(is_word_char(U'駆'));
	CHECK(is_word_char(U'々'));
	CHECK(is_word_char(U'ー'));
	CHECK(!is_word_char(U' '));
	CHECK(!is_word_char(U'・'));
	CHECK(!is_word_char(U'〜'));
	CHECK(!is_word_char(U'☆'));
	CHECK(!is_word_char(U'「'));
	CHECK(!is_word_char(U'!'));
	CHECK(!is_word_char(U'\U0001F3B5')); // 🎵
}

TEST(latin_base_letters) {
	CHECK_EQ(latin_base_letter(U'ō'), U'o');
	CHECK_EQ(latin_base_letter(U'é'), U'e');
	CHECK_EQ(latin_base_letter(U'û'), U'u');
	CHECK_EQ(latin_base_letter(U'ā'), U'a');
	CHECK_EQ(latin_base_letter(U'あ'), (char32_t)0);
}

// ---- kana -> romaji --------------------------------------------------------

TEST(kana_basic) {
	CHECK_EQ(romaji("あいうえお"), std::string("aiueo"));
	CHECK_EQ(romaji("しちつふじぢづ"), std::string("shichitsufujijizu"));
	CHECK_EQ(romaji("をん"), std::string("won"));
}

TEST(kana_digraphs) {
	CHECK_EQ(romaji("きゃきゅきょ"), std::string("kyakyukyo"));
	CHECK_EQ(romaji("しゃちゅじょ"), std::string("shachujo"));
	CHECK_EQ(romaji("ぢゃ"), std::string("ja"));
	CHECK_EQ(romaji("りゅう"), std::string("ryuu"));
	CHECK_EQ(romaji("いゃ"), std::string("iya")); // after a bare い: no merge
}

TEST(kana_small_vowels) {
	CHECK_EQ(romaji("ファ"), std::string("fa"));
	CHECK_EQ(romaji("ティ"), std::string("ti"));
	CHECK_EQ(romaji("ディ"), std::string("di"));
	CHECK_EQ(romaji("シェ"), std::string("she"));
	CHECK_EQ(romaji("チェ"), std::string("che"));
	CHECK_EQ(romaji("ウィ"), std::string("wi"));
	CHECK_EQ(romaji("イェ"), std::string("ye"));
	CHECK_EQ(romaji("ヴァ"), std::string("va"));
	CHECK_EQ(romaji("ツァ"), std::string("tsa"));
	CHECK_EQ(romaji("アァ"), std::string("aa"));
	CHECK_EQ(romaji("クヮ"), std::string("kwa"));
}

TEST(kana_sokuon) {
	CHECK_EQ(romaji("きって"), std::string("kitte"));
	CHECK_EQ(romaji("まっちゃ"), std::string("matcha"));
	CHECK_EQ(romaji("ざっし"), std::string("zasshi"));
	CHECK_EQ(romaji("っ"), std::string(""));
	CHECK_EQ(romaji("あっ"), std::string("a"));
	CHECK_EQ(romaji("きっきゃ"), std::string("kikkya"));
}

TEST(kana_long_mark_and_iteration) {
	CHECK_EQ(romaji("らーめん"), std::string("raamen"));
	CHECK_EQ(romaji("ー"), std::string(""));
	CHECK_EQ(romaji("いすゞ"), std::string("isuzu"));
	CHECK_EQ(romaji("こゝろ"), std::string("kokoro"));
	CHECK_EQ(romaji("ハヽ"), std::string("haha"));
}

// ---- canonical keys --------------------------------------------------------

TEST(canonical_keys) {
	CHECK_EQ(key("toukyou"), std::string("tokyo"));
	CHECK_EQ(key("tohkyoh"), std::string("tokyo"));
	CHECK_EQ(key("shimbun"), std::string("sinbun"));
	CHECK_EQ(key("matcha"), std::string("mattya"));
	CHECK_EQ(key("maccha"), std::string("mattya"));
	CHECK_EQ(key("jyaane"), std::string("zyane"));
	CHECK_EQ(key("tsuzuki"), std::string("tuzuki"));
	CHECK_EQ(key("tsudzuki"), std::string("tuzuki"));
	CHECK_EQ(key("konnichiwa"), std::string("konitiwa"));
	CHECK_EQ(key("oha"), std::string("oha"));
}

TEST(options_toggle_rules) {
	Options strict;
	strict.long_vowels = false;
	CHECK_EQ(canonicalize("toukyou", strict), std::string("toukyou"));
	Options ei;
	ei.ei_as_e = true;
	CHECK_EQ(canonicalize("sensei", ei), std::string("sense"));
	CHECK_EQ(canonicalize("sensei"), std::string("sensei"));
	Options v;
	v.v_as_b = false;
	CHECK_EQ(canonicalize("vaiorin", v), std::string("vaiorin"));
}

// ---- golden table (PLAN.md), kana-only rows; kanji rows need MeCab (milestone 3) ----

TEST(golden_tokyo) {
	check_group({ "とうきょう", "トーキョー", "ﾄｳｷｮｳ", "tokyo", "toukyou", "Tōkyō", "TOKYO", "tohkyoh", "tookyoo", "ＴＯＫＹＯ" });
}

TEST(golden_shinbun) {
	check_group({ "しんぶん", "シンブン", "shimbun", "shinbun", "sinbun" });
}

TEST(golden_konnichiha_without_reader) {
	// は read as "wa" needs MeCab's pronunciation (milestone 3); spelling it "ha" works now.
	check_group({ "こんにちは", "konnichiha", "konichiha", "konnnichiha" });
}

TEST(golden_violin) {
	check_group({ "ヴァイオリン", "バイオリン", "vaiorin", "baiorin" });
}

TEST(golden_matcha) {
	check_group({ "まっちゃ", "マッチャ", "matcha", "maccha", "mattya" });
}

TEST(golden_yoru_ni_kakeru_kana) {
	check_group({ "よるにかける", "ヨルニカケル", "yorunikakeru" });
	CHECK(matches("yoru ni kakeru", "よるにかける"));
	CHECK(matches("yoru ni kakeru", "ヨルニカケル"));
}

TEST(golden_ji_zu) {
	check_group({ "ちぢみ", "chijimi", "tidimi", "chidimi" });
	check_group({ "つづき", "tsuzuki", "tuduki", "tsudzuki" });
}

TEST(golden_romaji_systems) {
	check_group({ "しゃしん", "shashin", "syasin" });
	check_group({ "じゃあね", "jaane", "zyaane", "jyaane" });
	check_group({ "ふじ", "fuji", "huzi", "hudi" });
	check_group({ "ちゃ", "cha", "tya", "cya" });
}

TEST(golden_long_vowels) {
	check_group({ "おおさか", "oosaka", "osaka", "ōsaka", "ohsaka", "Ôsaka" });
	check_group({ "ラーメン", "らあめん", "ramen", "raamen" });
}

// ---- matching behaviour ----------------------------------------------------

TEST(width_and_punctuation) {
	CHECK(matches("abc", "ＡＢＣ"));
	CHECK(matches("helloworld", "Hello, World!"));
	CHECK(matches("hello world", "Hello, World!"));
	CHECK(matches("sensei", "sen-sei"));
	CHECK(matches("夜に", "夜に駆ける (Racing into the Night)"));
	CHECK(matches("racing night", "夜に駆ける (Racing into the Night)"));
	CHECK(matches("beyonce", "Beyoncé"));
}

TEST(kanji_matches_literally) {
	CHECK(matches("駆ける", "夜に駆ける"));
	CHECK(matches("駆", "夜に駆ける"));
	check_no_match("走る", "夜に駆ける");
}

TEST(word_boundary_keys) {
	// Segment key: a query starting at a word keeps matching after "ou" collapses across words.
	CHECK(matches("uta", "kono uta"));
	// Whole key: the same words typed without the space.
	CHECK(matches("konouta", "kono uta"));
	CHECK(matches("kono uta", "kono uta"));
}

TEST(query_is_and_of_tokens) {
	CHECK(matches("matcha rate", "まっちゃ ラテ"));
	check_no_match("matcha coffee", "まっちゃ ラテ");
	CHECK(query_matches(make_query("matcha coffee"), { make_field_keys("まっちゃ"), make_field_keys("coffee") }));
}

TEST(empty_query_matches_everything) {
	CHECK(matches("", "anything"));
	CHECK(matches("  ・☆  ", "anything"));
	CHECK(make_query("  ・☆  ").empty());
}

TEST(prefix_while_typing) {
	CHECK(matches("tok", "とうきょう"));
	CHECK(matches("tou", "とうきょう"));
	CHECK(matches("shin", "しんぶん"));
	CHECK(matches("mat", "まっちゃ"));
}

TEST(negatives) {
	check_no_match("wana", "はな");
	check_no_match("kitta", "きた");
	check_no_match("kita", "きった");
	check_no_match("sima", "しんま");
	check_no_match("ga", "かき");
	check_no_match("tokyo", "きょうと");
}

// ---- numbers ----------------------------------------------------------------------------

TEST(number_readings) {
	auto r = [](const char* d) { return u32_to_utf8(number_reading(utf8_to_u32(d))); };
	CHECK_EQ(r("0"), std::string("ぜろ"));
	CHECK_EQ(r("3"), std::string("さん"));
	CHECK_EQ(r("10"), std::string("じゅう"));
	CHECK_EQ(r("17"), std::string("じゅうなな"));
	CHECK_EQ(r("300"), std::string("さんびゃく"));
	CHECK_EQ(r("600"), std::string("ろっぴゃく"));
	CHECK_EQ(r("800"), std::string("はっぴゃく"));
	CHECK_EQ(r("3000"), std::string("さんぜん"));
	CHECK_EQ(r("8000"), std::string("はっせん"));
	CHECK_EQ(r("2020"), std::string("にせんにじゅう"));
	CHECK_EQ(r("10000"), std::string("いちまん"));
	CHECK_EQ(r("15000"), std::string("いちまんごせん"));
	CHECK_EQ(r("100000000"), std::string("いちおく"));
	CHECK_EQ(r("01"), std::string("ぜろいち")); // leading zero: digit by digit
}

TEST(numbers_in_fields_match_their_reading) {
	CHECK(matches("さん", "3"));
	CHECK(matches("sanbyaku", "300"));
	CHECK(matches("にせんにじゅう", "2020"));
	CHECK(matches("3", "3")); // digits still match as typed
	CHECK(matches("300", "300"));
	// Digits in the query are not spelled out.
	check_no_match("4", "よん");
	check_no_match("3", "さんぽ");
}
