#include "stdafx.h"

#include "engine.h"
#include "version.h"

#include "reader/mecab_reader.h"
#include "store/cached_reader.h"
#include "store/overrides.h"
#include "store/reading_store.h"

#include <chrono>
#include <memory>
#include <mutex>

namespace jpnorm {

namespace {

// Changes when the bundled dictionary changes; part of the cache key in readings.db.
constexpr const char* kDictId = "ipadic-2.7.0-20070801";

std::string native_path(const char* path) {
	pfc::string8 out;
	if (foobar2000_io::extract_native_path(path, out)) return out.c_str();
	return path;
}

struct Engine {
	std::unique_ptr<MecabReader> mecab;
	std::unique_ptr<ReadingStore> store;
	std::unique_ptr<CachedReader> cached;
	std::unique_ptr<Overrides> overrides;
	std::unique_ptr<OverridingReader> reader;
	std::string db_path, dict_error, store_error;

	void open() {
		const auto t0 = std::chrono::steady_clock::now();
		std::string error;

		// The store holds the reading cache and the user's overrides. Without it the cache is
		// lost (every string is analyzed again each session) and overrides last one session.
		const std::string dbdir = native_path(core_api::pathInProfile("jpnorm"));
		CreateDirectoryW(pfc::stringcvt::string_wide_from_utf8(dbdir.c_str()), nullptr);
		const std::string db = dbdir + "\\readings.db";
		store = ReadingStore::open(db, std::string(kDictId) + "/" + CachedReader::kFormat, error);
		db_path = db;
		if (!store) {
			store_error = error;
			FB2K_console_formatter() << JPNORM_NAME ": reading database unavailable (" << db.c_str() << "): " << error.c_str()
				<< " (reading overrides will not be saved)";
		}
		overrides = std::make_unique<Overrides>(store.get());

		const std::string dicdir = std::string(pfc::string_directory(native_path(core_api::get_my_full_path()).c_str()).c_str()) + "\\dict";
		mecab = MecabReader::open(dicdir, error);
		if (!mecab) {
			dict_error = error;
			FB2K_console_formatter() << JPNORM_NAME ": cannot load the dictionary from " << dicdir.c_str() << ": " << error.c_str()
				<< " (kanji readings disabled)";
			return;
		}
		if (store) cached = std::make_unique<CachedReader>(*mecab, *store);
		reader = std::make_unique<OverridingReader>(cached ? static_cast<const Reader&>(*cached) : *mecab, *overrides);

		const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
		FB2K_console_formatter() << JPNORM_NAME ": dictionary loaded in " << (int64_t)ms << " ms"
			<< (store ? pfc::format(", reading cache: ", (uint64_t)store->cache_size(), " entries") : pfc::string8());
	}
};

Engine& engine() {
	static Engine e;
	static std::once_flag once;
	std::call_once(once, [] { e.open(); });
	return e;
}

} // namespace

const Reader* engine_reader() { return engine().reader.get(); }

Overrides& engine_overrides() { return *engine().overrides; }

EngineInfo engine_info() {
	Engine& e = engine();
	EngineInfo i;
	i.dictionary = kDictId;
	i.dictionary_loaded = e.mecab != nullptr;
	i.dictionary_error = e.dict_error;
	i.database_path = e.db_path;
	i.database_open = e.store != nullptr;
	i.database_error = e.store_error;
	i.cache_entries = e.store ? e.store->cache_size() : 0;
	return i;
}

void engine_clear_cache() {
	Engine& e = engine();
	if (e.store) e.store->clear_cache();
}

std::shared_ptr<void> engine_cache_batch() {
	Engine& e = engine();
	if (!e.store) return {};
	return std::make_shared<ReadingStore::Batch>(*e.store);
}

} // namespace jpnorm
