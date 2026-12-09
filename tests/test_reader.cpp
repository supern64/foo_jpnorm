// Tests that need the compiled dictionary (_build\dict\ipadic; tools\test.ps1 builds it).

#include "test.h"
#include "test_support.h"

#include "normalize/normalizer.h"
#include "reader/mecab_reader.h"
#include "store/cached_reader.h"
#include "store/reading_store.h"

#include <filesystem>
#include <initializer_list>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

using namespace jpnorm;
namespace fs = std::filesystem;

namespace {

fs::path exe_dir() {
	wchar_t buf[MAX_PATH * 4];
	GetModuleFileNameW(nullptr, buf, (DWORD)std::size(buf));
	return fs::path(buf).parent_path();
}

fs::path dict_dir() { return exe_dir().parent_path() / "dict" / "ipadic"; } // _build\x64_*\..\dict\ipadic

const Reader* reader() { return test_reader(); }

bool matches(const char* query, const char* field) {
	return query_matches(make_query(query, {}, reader()), { make_field_keys(field, {}, reader()) });
}

void check_group(std::initializer_list<const char*> group) {
	for (const char* q : group)
		for (const char* f : group)
			CHECK_MSG(matches(q, f), std::string("query \"") + q + "\" should match \"" + f + "\"");
}

void check_no_match(const char* query, const char* field) {
	CHECK_MSG(!matches(query, field), std::string("query \"") + query + "\" should NOT match \"" + field + "\"");
}

// Temporary folder, removed on destruction.
struct TempDir {
	fs::path path;
	explicit TempDir(const wchar_t* name) {
		path = fs::temp_directory_path() / name;
		fs::remove_all(path);
		fs::create_directories(path);
	}
	~TempDir() {
		std::error_code ec;
		fs::remove_all(path, ec);
	}
};

} // namespace

std::string to_utf8(const fs::path& p) {
	const std::wstring w = p.wstring();
	const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
	std::string s(n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
	return s;
}

fs::path repo_root() { return exe_dir().parent_path().parent_path(); } // _build\x64_* -> repo

const Reader* test_reader() {
	static std::unique_ptr<MecabReader> r = [] {
		std::string error;
		auto rd = MecabReader::open(to_utf8(dict_dir()), error);
		if (!rd) std::printf("  !! cannot open dictionary at %s: %s (run tools\\build-dict.ps1)\n", to_utf8(dict_dir()).c_str(), error.c_str());
		return rd;
	}();
	return r.get();
}

// ---- MeCab --------------------------------------------------------------------

TEST(mecab_opens_dictionary) {
	CHECK(reader() != nullptr);
}

TEST(mecab_readings_and_pronunciations) {
	if (!reader()) return;
	auto m = reader()->analyze("東京");
	CHECK_EQ(m.size(), (size_t)1);
	if (m.size() == 1) {
		CHECK_EQ(m[0].surface, std::string("東京"));
		CHECK_EQ(m[0].reading, std::string("トウキョウ"));
		CHECK_EQ(m[0].pronunciation, std::string("トーキョー"));
	}
	m = reader()->analyze("君の名は");
	CHECK(!m.empty());
	if (!m.empty()) {
		CHECK_EQ(m.back().surface, std::string("は"));
		CHECK_EQ(m.back().reading, std::string("ハ"));
		CHECK_EQ(m.back().pronunciation, std::string("ワ"));
	}
}

TEST(mecab_unknown_words_have_no_reading) {
	if (!reader()) return;
	auto m = reader()->analyze("zzqx");
	CHECK_EQ(m.size(), (size_t)1);
	if (!m.empty()) CHECK(m[0].reading.empty());
	CHECK(reader()->analyze("").empty());
}

TEST(mecab_dictionary_path_with_japanese_characters) {
	TempDir tmp(L"jpnorm_test_辞書フォルダ");
	const fs::path dst = tmp.path / L"ipadic 辞書";
	fs::copy(dict_dir(), dst, fs::copy_options::recursive);
	std::string error;
	auto r = MecabReader::open(to_utf8(dst), error);
	CHECK_MSG(r != nullptr, "open failed: " + error);
	if (r) CHECK_EQ(r->analyze("夜").size(), (size_t)1);
}

TEST(mecab_missing_dictionary_fails_cleanly) {
	std::string error;
	auto r = MecabReader::open(to_utf8(exe_dir() / "no-such-dict"), error);
	CHECK(r == nullptr);
	CHECK(!error.empty());
}

// ---- golden table, kanji rows ------------------------------------------------------

TEST(golden_kanji_tokyo) {
	check_group({ "東京", "とうきょう", "トーキョー", "tokyo", "toukyou", "Tōkyō" });
}

TEST(golden_kanji_shinbun) {
	check_group({ "新聞", "しんぶん", "shimbun", "shinbun", "sinbun" });
}

TEST(golden_kanji_yoru_ni_kakeru) {
	check_group({ "夜に駆ける", "よるにかける", "ヨルニカケル", "yorunikakeru" });
	CHECK(matches("yoru ni kakeru", "夜に駆ける"));
	CHECK(matches("yoru", "夜に駆ける"));
	CHECK(matches("kakeru", "夜に駆ける"));
	CHECK(matches("駆ける", "夜に駆ける"));
}

TEST(golden_kanji_matcha) {
	check_group({ "抹茶", "まっちゃ", "matcha", "maccha", "mattya" });
}

TEST(golden_konnichiwa) {
	// は as wa comes from MeCab's pronunciation; the "ha" spelling still works via the reading.
	check_group({ "こんにちは", "konnichiwa", "konichiwa" });
	CHECK(matches("konnichiha", "こんにちは"));
	// Two romaji spellings never reach MeCab, so ha and wa stay different between them.
	check_no_match("konnichiha", "konnichiwa");
}

TEST(sokuon_across_word_boundary) {
	CHECK(matches("matcha", "まっちゃ"));
	CHECK(matches("kitte", "切手"));
	CHECK(matches("zasshi", "雑誌"));
}

TEST(particles_wa_and_e) {
	CHECK(matches("kimi no na wa", "君の名は"));
	CHECK(matches("kiminonawa", "君の名は。"));
	CHECK(matches("kimi no na ha", "君の名は"));
}

TEST(word_boundaries_from_mecab) {
	// Without the analyzer a kana run is one word, so "uta" could not find この歌 / このうた.
	CHECK(matches("uta", "このうた"));
	CHECK(matches("uta", "この歌"));
	CHECK(matches("konouta", "この歌"));
}

TEST(mixed_scripts_with_reader) {
	CHECK(matches("racing night", "夜に駆ける (Racing into the Night)"));
	CHECK(matches("yoasobi", "YOASOBI"));
	CHECK(matches("ヨアソビ", "ヨアソビ"));
	CHECK(matches("2", "ラブソング2"));
}

TEST(negatives_with_reader) {
	check_no_match("wana", "はな");
	check_no_match("kitta", "きた");
	check_no_match("tokyo", "京都");
	check_no_match("kyoto", "東京");
	check_no_match("hashiru", "夜に駆ける");
}

TEST(numbers_with_reader) {
	// Field 3枚目の地図 is found by its spelled-out reading (not the other way round).
	for (const char* q : { "さんまいめのちず", "sanmaimenochizu", "サンマイメノチズ", "sanmaime chizu" })
		CHECK_MSG(matches(q, "3枚目の地図"), std::string("query \"") + q + "\" should match 3枚目の地図");
	CHECK(matches("3枚目", "3枚目の地図"));
	CHECK(matches("さんまいめ", "3枚目"));
	check_no_match("4", "米津玄師");
}

// ---- reading cache ------------------------------------------------------------------

TEST(cache_serialize_roundtrip) {
	const std::vector<Morpheme> in = { { "東京", "トウキョウ", "トーキョー" }, { "abc", "", "" } };
	const auto out = CachedReader::deserialize(CachedReader::serialize(in));
	CHECK_EQ(out.size(), in.size());
	for (size_t i = 0; i < out.size() && i < in.size(); ++i) {
		CHECK_EQ(out[i].surface, in[i].surface);
		CHECK_EQ(out[i].reading, in[i].reading);
		CHECK_EQ(out[i].pronunciation, in[i].pronunciation);
	}
}

TEST(cache_stores_and_reuses_results) {
	if (!reader()) return;
	TempDir tmp(L"jpnorm_test_キャッシュ");
	const std::string db = to_utf8(tmp.path / L"readings.db");
	std::string error;
	{
		auto store = ReadingStore::open(db, "ipadic+m1", error);
		CHECK_MSG(store != nullptr, error);
		if (!store) return;
		CachedReader cached(*reader(), *store);
		const auto first = cached.analyze("夜に駆ける");
		const auto second = cached.analyze("夜に駆ける");
		CHECK_EQ(store->cache_size(), (size_t)1);
		CHECK_EQ(first.size(), second.size());
		CHECK(!first.empty() && first[0].reading == second[0].reading);
		CHECK(matches("yoru", "夜に駆ける"));
		CHECK(query_matches(make_query("yoru ni kakeru", {}, &cached), { make_field_keys("夜に駆ける", {}, &cached) }));
		{
			ReadingStore::Batch batch(*store);
			cached.analyze("東京");
			cached.analyze("新聞");
		}
		CHECK_EQ(store->cache_size(), (size_t)3);
	}
	{
		// Same dictionary: cache survives reopening.
		auto store = ReadingStore::open(db, "ipadic+m1", error);
		CHECK(store && store->cache_size() == 3);
	}
	{
		// Different dictionary id: cache is emptied.
		auto store = ReadingStore::open(db, "other-dict+m1", error);
		CHECK(store && store->cache_size() == 0);
	}
}
