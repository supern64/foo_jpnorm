#include "test.h"
#include "test_support.h"

#include "normalize/key_index.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <random>
#include <thread>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

using namespace jpnorm;

namespace {

KeyIndex make_index(const Reader* reader = nullptr) {
	return KeyIndex([reader](std::string_view text) { return make_field_keys(text, {}, reader); });
}

std::vector<uint32_t> find(const KeyIndex& idx, const char* query, const Reader* reader = nullptr) {
	return idx.search(make_query(query, {}, reader));
}

std::vector<uint32_t> slots(std::initializer_list<uint32_t> s) { return s; }

std::string show_slots(const std::vector<uint32_t>& v) {
	std::string s = "[";
	for (size_t i = 0; i < v.size(); ++i) s += (i ? "," : "") + std::to_string(v[i]);
	return s + "]";
}

#define CHECK_SLOTS(actual, expected) CHECK_MSG((actual) == (expected), "got " + show_slots(actual) + ", want " + show_slots(expected))

} // namespace

TEST(index_basic_search) {
	auto idx = make_index();
	idx.set(0, { "とうきょう", "Kenji", "Hikari" });
	idx.set(1, { "おおさか", "Kenji", "Sora" });
	idx.set(2, { "まっちゃ", "Ryuu", "Hikari" });
	CHECK_SLOTS(find(idx, "tokyo"), slots({ 0 }));
	CHECK_SLOTS(find(idx, "kenji"), slots({ 0, 1 }));
	CHECK_SLOTS(find(idx, "hikari"), slots({ 0, 2 }));
	CHECK_SLOTS(find(idx, "matcha ryu"), slots({ 2 }));
	CHECK_SLOTS(find(idx, "matcha kenji"), slots({}));
	CHECK_SLOTS(find(idx, ""), slots({ 0, 1, 2 }));
	CHECK_EQ(idx.slot_count(), (size_t)3);
	CHECK_EQ(idx.string_count(), (size_t)7); // shared artist / album strings stored once
}

TEST(index_tokens_may_match_different_fields) {
	auto idx = make_index();
	idx.set(0, { "よるにかける", "YOASOBI" });
	CHECK_SLOTS(find(idx, "yoasobi yoru"), slots({ 0 }));
}

TEST(index_update_and_erase_release_strings) {
	auto idx = make_index();
	idx.set(0, { "umi", "kumo" });
	idx.set(1, { "yama", "kumo" });
	CHECK_EQ(idx.string_count(), (size_t)3);
	idx.set(0, { "hoshi", "kumo" }); // modified tags
	CHECK_SLOTS(find(idx, "umi"), slots({}));
	CHECK_SLOTS(find(idx, "hoshi"), slots({ 0 }));
	CHECK_EQ(idx.string_count(), (size_t)3);
	idx.erase(1);
	CHECK_SLOTS(find(idx, "kumo"), slots({ 0 }));
	CHECK_EQ(idx.string_count(), (size_t)2);
	idx.erase(0);
	idx.erase(0); // twice is harmless
	CHECK_EQ(idx.string_count(), (size_t)0);
	CHECK_EQ(idx.slot_count(), (size_t)0);
	idx.set(5, { "reused" }); // freed string ids are reused; sparse slots are fine
	CHECK_SLOTS(find(idx, "reused"), slots({ 5 }));
}

TEST(index_duplicate_values_in_one_slot) {
	auto idx = make_index();
	idx.set(0, { "same", "same", "" });
	CHECK_EQ(idx.string_count(), (size_t)1);
	idx.erase(0);
	CHECK_EQ(idx.string_count(), (size_t)0);
}

TEST(index_keys_of) {
	auto idx = make_index();
	idx.set(0, { "とうきょう" });
	FieldKeys k;
	CHECK(idx.keys_of("とうきょう", k));
	CHECK(!k.romaji.empty() && k.romaji[0] == "tokyo");
	CHECK(!idx.keys_of("missing", k));
}

TEST(index_with_reader) {
	const Reader* r = test_reader();
	if (!r) return;
	auto idx = make_index(r);
	idx.set(0, { "夜に駆ける", "YOASOBI", "THE BOOK" });
	idx.set(1, { "黄金魂", "ハンブレッダーズ" });
	idx.set(2, { "東京フラッシュ", "Vaundy" });
	CHECK_SLOTS(find(idx, "yoru ni kakeru", r), slots({ 0 }));
	CHECK_SLOTS(find(idx, "tokyo", r), slots({ 2 }));
	CHECK_SLOTS(find(idx, "東京", r), slots({ 2 }));
	CHECK_SLOTS(find(idx, "おうごん", r), slots({ 1 }));
}

TEST(index_concurrent_search_while_updating) {
	auto idx = make_index();
	for (uint32_t i = 0; i < 2000; ++i) idx.set(i, { "track " + std::to_string(i), "artist " + std::to_string(i % 50) });
	std::atomic<bool> stop{ false };
	std::atomic<int> searches{ 0 };
	std::thread reader([&] {
		const auto q = make_query("artist 7");
		while (!stop) {
			auto r = idx.search(q);
			(void)r;
			++searches;
		}
	});
	for (uint32_t round = 0; round < 3; ++round)
		for (uint32_t i = 0; i < 2000; ++i) idx.set(i, { "track " + std::to_string(i + round), "artist " + std::to_string((i + round) % 50) });
	stop = true;
	reader.join();
	CHECK(searches > 0);
	CHECK_EQ(idx.slot_count(), (size_t)2000);
}

// ---- benchmark: tools\test.ps1 -Filter bench -Configuration Release ---------------

namespace {

// Surface forms from IPADIC noun lists: real kanji / kana words with dictionary readings.
std::vector<std::string> load_nouns() {
	std::vector<std::string> words;
	for (const char* file : { "Noun.csv", "Noun.proper.csv", "Noun.name.csv", "Noun.place.csv" }) {
		std::ifstream in(repo_root() / "third_party" / "mecab-ipadic" / file, std::ios::binary);
		std::string line;
		while (std::getline(in, line)) {
			const std::string euc = line.substr(0, line.find(','));
			const int wn = MultiByteToWideChar(20932, 0, euc.data(), (int)euc.size(), nullptr, 0);
			std::wstring w(wn, L'\0');
			MultiByteToWideChar(20932, 0, euc.data(), (int)euc.size(), w.data(), wn);
			if (w.size() >= 2 && w.size() <= 6) words.push_back(to_utf8(std::filesystem::path(w)));
		}
	}
	return words;
}

double ms_since(std::chrono::steady_clock::time_point t0) {
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

} // namespace

TEST(bench_50k_tracks) {
	const Reader* r = test_reader();
	if (!r) return;
	std::vector<std::string> nouns = load_nouns();
	CHECK(nouns.size() > 10000);
	if (nouns.size() < 1000) return;

	std::mt19937 rng(42);
	auto pick = [&] { return nouns[rng() % nouns.size()]; };
	const char* particles[] = { "の", "に", "を", "と", "", "", "" };
	auto phrase = [&](int words) {
		std::string s;
		for (int i = 0; i < words; ++i) {
			if (i) s += particles[rng() % std::size(particles)];
			s += pick();
		}
		return s;
	};

	std::vector<std::string> artists(3000), albums(6000);
	for (auto& a : artists) a = phrase(1 + rng() % 2);
	for (auto& a : albums) a = phrase(1 + rng() % 3);

	const uint32_t kTracks = 50000;
	auto idx = make_index(r);
	auto t0 = std::chrono::steady_clock::now();
	for (uint32_t i = 0; i < kTracks; ++i) {
		const uint32_t album = rng() % albums.size();
		const std::string& artist = artists[album % artists.size()];
		idx.set(i, { phrase(2 + rng() % 3), artist, albums[album], artist });
	}
	const double build_ms = ms_since(t0);
	std::printf("  index: %u tracks, %zu unique strings, built in %.0f ms (MeCab, no cache)\n", kTracks, idx.string_count(), build_ms);

	// Queries a user would type: romaji, kana, kanji, prefixes, multi-word.
	const std::string sample = nouns[1234];
	const char* queries[] = { "a", "to", "tokyo", "yoru ni", "kimi no na", "とうきょう", "東京", "の", "ka ga mi", "zzzzz" };
	double worst = 0;
	for (const char* qs : queries) {
		const auto q = make_query(qs, {}, r);
		size_t hits = 0;
		const int kRuns = 5;
		auto t1 = std::chrono::steady_clock::now();
		for (int i = 0; i < kRuns; ++i) hits = idx.search(q).size();
		const double avg = ms_since(t1) / kRuns;
		worst = std::max(worst, avg);
		std::printf("  search %-12s %6zu hits  %6.1f ms\n", qs, hits, avg);
	}
	auto t2 = std::chrono::steady_clock::now();
	const auto q = make_query(sample, {}, r);
	const double query_ms = ms_since(t2);
	std::printf("  query normalization (MeCab) for %s: %.2f ms\n", sample.c_str(), query_ms);
#ifdef NDEBUG
	CHECK_MSG(worst < 100.0, "slowest search " + std::to_string(worst) + " ms exceeds the 100 ms target");
#endif
}

// ---- query-syntax fallback ------------------------------------------------------

#include "normalize/query_syntax.h"

TEST(query_syntax_detection) {
	std::string q;
	CHECK(fb2k_query_syntax("%artist% HAS yoasobi", q));
	CHECK_EQ(q, std::string("%artist% HAS yoasobi"));
	CHECK(fb2k_query_syntax("  =%genre% IS rock ", q));
	CHECK_EQ(q, std::string("%genre% IS rock"));
	CHECK(fb2k_query_syntax("=yoasobi", q)); // '=' forces it even without operators
	CHECK_EQ(q, std::string("yoasobi"));
	CHECK(fb2k_query_syntax("(%rating% GREATER 3)", q));
	CHECK(fb2k_query_syntax("NOT %title% HAS live", q));
	CHECK(!fb2k_query_syntax("", q));
	CHECK(!fb2k_query_syntax("=", q));
	CHECK(!fb2k_query_syntax("rock and roll", q));   // lower-case words stay normal searches
	CHECK(!fb2k_query_syntax("yoru ni kakeru", q));
	CHECK(!fb2k_query_syntax("ISLAND", q));          // operator must be the whole token
	CHECK(!fb2k_query_syntax("夜に駆ける", q));
}
