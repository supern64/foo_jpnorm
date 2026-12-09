// Phrase and field overrides: Overrides, OverridingReader, their storage and TSV form.

#include "test.h"
#include "test_support.h"

#include "normalize/key_index.h"
#include "normalize/normalizer.h"
#include "store/cached_reader.h"
#include "store/overrides.h"
#include "store/reading_store.h"

#include <filesystem>

using namespace jpnorm;
namespace fs = std::filesystem;

namespace {

bool matches(const Reader* r, const char* query, const char* field) {
	return query_matches(make_query(query, {}, r), { make_field_keys(field, {}, r) });
}

struct TempDb {
	fs::path dir;
	std::string path;
	TempDb() {
		dir = fs::temp_directory_path() / L"jpnorm_test_上書き";
		fs::remove_all(dir);
		fs::create_directories(dir);
		path = to_utf8(dir / L"readings.db");
	}
	~TempDb() {
		std::error_code ec;
		fs::remove_all(dir, ec);
	}
};

} // namespace

TEST(phrase_override_replaces_reading) {
	const Reader* mecab = test_reader();
	if (!mecab) return;
	Overrides o;
	OverridingReader r(*mecab, o);
	CHECK(!matches(&r, "hoshimachi", "星街すいせい")); // IPADIC: ほしがい
	CHECK(o.set_phrase("星街", "ほしまち"));
	CHECK(matches(&r, "hoshimachi", "星街すいせい"));
	CHECK(matches(&r, "hoshimachi suisei", "星街すいせい"));
	CHECK(matches(&r, "星街", "星街すいせい")); // literal text still matches
	CHECK(!matches(&r, "hoshigai", "星街すいせい")); // the override replaces the dictionary reading
	// The query side reads kanji through the same phrases.
	CHECK(matches(&r, "星街", "ほしまちすいせい"));
}

TEST(phrase_override_longest_match_first) {
	const Reader* mecab = test_reader();
	if (!mecab) return;
	Overrides o;
	o.set_phrase("星", "すたー");
	o.set_phrase("星街", "ほしまち");
	OverridingReader r(*mecab, o);
	const auto m = r.analyze("星街と星");
	CHECK(m.size() >= 3);
	if (m.size() < 3) return;
	CHECK_EQ(m.front().surface, std::string("星街"));
	CHECK_EQ(m.front().reading, std::string("ほしまち"));
	CHECK(m.front().overridden);
	CHECK_EQ(m.back().reading, std::string("すたー"));
	CHECK(!m[1].overridden); // と, from MeCab
}

TEST(phrase_override_romaji_and_mixed_readings) {
	const Reader* mecab = test_reader();
	if (!mecab) return;
	Overrides o;
	OverridingReader r(*mecab, o);
	CHECK(!matches(&r, "yonezu", "米津玄師"));
	o.set_phrase("米津", "yonezu"); // romaji reading
	CHECK(matches(&r, "yonezu", "米津玄師"));
	CHECK(matches(&r, "よねづ", "米津玄師"));
	CHECK(matches(&r, "yonezu", "米津 玄師"));
	o.set_phrase("黄金魂", "おうごんソウル"); // kana and katakana mixed
	CHECK(matches(&r, "ougonsouru", "黄金魂"));
	o.set_phrase("黄金魂", "おうごんsoul"); // kana and Latin mixed
	CHECK(matches(&r, "ougon", "黄金魂"));
	CHECK(matches(&r, "soul", "黄金魂"));
}

TEST(phrase_override_on_latin_text) {
	const Reader* mecab = test_reader();
	if (!mecab) return;
	Overrides o;
	OverridingReader r(*mecab, o);
	CHECK(!matches(&r, "banpu", "BUMP OF CHICKEN"));
	o.set_phrase("BUMP", "バンプ");
	CHECK(matches(&r, "banpu", "BUMP OF CHICKEN"));
	CHECK(matches(&r, "ばんぷ", "BUMP OF CHICKEN"));
	CHECK(matches(&r, "bump of chicken", "BUMP OF CHICKEN"));
	CHECK(matches(&r, "chicken", "ＢＵＭＰ ＯＦ ＣＨＩＣＫＥＮ")); // width-folded phrase match
	CHECK(matches(&r, "banpu", "ＢＵＭＰ ＯＦ ＣＨＩＣＫＥＮ"));
}

TEST(phrase_set_and_remove) {
	Overrides o;
	CHECK(!o.set_phrase("  ", "x"));
	CHECK(o.set_phrase(" 星街 ", " ほしまち "));
	CHECK(!o.set_phrase("星街", "ほしまち")); // unchanged
	CHECK_EQ(o.phrases().size(), (size_t)1);
	const auto list = o.phrases();
	CHECK_EQ(list[0].phrase, std::string("星街"));
	CHECK_EQ(list[0].reading, std::string("ほしまち"));
	CHECK(o.set_phrase("Ｒ", "あーる"));
	CHECK(o.set_phrase("R", "あーる")); // same folded phrase: replaces the fullwidth one
	CHECK_EQ(o.phrases().size(), (size_t)2);
	CHECK(o.set_phrase("星街", "")); // empty reading removes
	CHECK(!o.remove_phrase("星街"));
	CHECK(o.remove_phrase("ｒ"));
	CHECK(o.phrases().empty());
}

TEST(field_overrides_lookup_and_move) {
	Overrides o;
	CHECK(!o.has_field_overrides());
	CHECK(o.set_field({ "file://C:\\a.flac", 0, "title", "黄金魂", "おうごんソウル" }));
	CHECK(o.set_field({ "file://C:\\a.flac", 0, "artist", "氣志團", "きしだん" }));
	CHECK(!o.set_field({ "file://C:\\a.flac", 0, "title", "黄金魂", "おうごんソウル" }));
	CHECK(o.has_field_overrides());
	CHECK(o.field_reading("file://C:\\a.flac", 0, "title", "黄金魂") == std::optional<std::string>("おうごんソウル"));
	CHECK(!o.field_reading("file://C:\\a.flac", 1, "title", "黄金魂"));      // other subsong
	CHECK(!o.field_reading("file://C:\\a.flac", 0, "album", "黄金魂"));      // other field
	CHECK(!o.field_reading("file://C:\\a.flac", 0, "title", "黄金魂 (Live)")); // tag changed
	CHECK_EQ(o.move_path("file://C:\\a.flac", "file://D:\\b.flac"), (size_t)2);
	CHECK(!o.field_reading("file://C:\\a.flac", 0, "title", "黄金魂"));
	CHECK(o.field_reading("file://D:\\b.flac", 0, "title", "黄金魂") == std::optional<std::string>("おうごんソウル"));
	CHECK(o.set_field({ "file://D:\\b.flac", 0, "title", "黄金魂", "" })); // empty reading removes
	CHECK(o.remove_field("file://D:\\b.flac", 0, "artist", "氣志團"));
	CHECK(!o.has_field_overrides());
}

TEST(overrides_persist_in_store) {
	TempDb db;
	std::string error;
	{
		auto store = ReadingStore::open(db.path, "dict-a", error);
		CHECK_MSG(store != nullptr, error);
		if (!store) return;
		Overrides o(store.get());
		o.set_phrase("星街", "ほしまち");
		o.set_phrase("米津", "よねづ");
		o.remove_phrase("米津");
		o.set_field({ "file://C:\\曲\\a.flac", 2, "title", "黄金魂", "おうごんソウル" });
		o.set_field({ "file://C:\\曲\\x.flac", 0, "title", "x", "えっくす" });
		o.remove_field("file://C:\\曲\\x.flac", 0, "title", "x");
		o.move_path("file://C:\\曲\\a.flac", "file://C:\\曲\\b.flac");
	}
	{
		// A different dictionary empties the reading cache, never the overrides.
		auto store = ReadingStore::open(db.path, "dict-b", error);
		CHECK(store != nullptr);
		if (!store) return;
		Overrides o(store.get());
		CHECK_EQ(o.phrases().size(), (size_t)1);
		CHECK_EQ(o.field_overrides().size(), (size_t)1);
		CHECK(o.field_reading("file://C:\\曲\\b.flac", 2, "title", "黄金魂") == std::optional<std::string>("おうごんソウル"));
	}
}

TEST(overrides_tsv_roundtrip) {
	Overrides a;
	a.set_phrase("星街", "ほしまち");
	a.set_phrase("tab\there", "back\\slash");
	a.set_field({ "file://C:\\a\tb.flac", 3, "album artist", "line\nbreak", "おうごんソウル" });
	const std::string tsv = a.export_tsv();

	Overrides b;
	const auto r = b.import_tsv("\xEF\xBB\xBF" + tsv + "garbage line\nphrase\tonly-two\n");
	CHECK_EQ(r.phrases, (size_t)2);
	CHECK_EQ(r.fields, (size_t)1);
	CHECK_EQ(r.skipped, (size_t)2);
	CHECK_EQ(r.changed_paths.size(), (size_t)1);
	CHECK_EQ(b.export_tsv(), tsv);
	CHECK(b.field_reading("file://C:\\a\tb.flac", 3, "album artist", "line\nbreak").has_value());

	// Importing again changes nothing.
	const auto again = b.import_tsv(tsv);
	CHECK(again.changed_phrases.empty() && again.changed_paths.empty());
}

TEST(key_index_rekey_after_phrase_change) {
	const Reader* mecab = test_reader();
	if (!mecab) return;
	Overrides o;
	OverridingReader r(*mecab, o);
	KeyIndex idx([&](std::string_view t) { return make_field_keys(t, {}, &r); });
	idx.set(0, { "星街すいせい", "Stellar Stellar" });
	idx.set(1, { "夜に駆ける" });
	idx.set(2, { "星街すいせい" });
	CHECK(idx.search(make_query("hoshimachi", {}, &r)).empty());

	o.set_phrase("星街", "ほしまち");
	const auto contains = [](const std::string& text) { return text.find("星街") != std::string::npos; };
	CHECK_EQ(idx.rekey(contains), (size_t)1); // one unique string
	CHECK(idx.search(make_query("hoshimachi", {}, &r)) == (std::vector<uint32_t>{ 0, 2 }));
	CHECK_EQ(idx.count_slots(contains), (size_t)2);
}
