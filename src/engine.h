#pragma once

#include "normalize/reader.h"

#include <memory>
#include <string>

namespace jpnorm {

class Overrides;

// The component's shared reading machinery: phrase overrides, in front of the SQLite reading
// cache (<profile>\jpnorm\readings.db), in front of MeCab with the bundled dictionary
// (<component folder>\dict).
// Opened on first use; returns null if the dictionary cannot be loaded (the reason goes to the
// console), in which case callers fall back to matching without kanji readings.
const Reader* engine_reader();

// The user's phrase and field overrides (stored in readings.db). engine_reader() applies the
// phrases; LibraryIndex applies the field overrides. After changing them, tell LibraryIndex.
Overrides& engine_overrides();

// For the Preferences page.
struct EngineInfo {
	std::string dictionary; // id of the bundled dictionary
	bool dictionary_loaded = false;
	std::string dictionary_error;
	std::string database_path; // readings.db
	bool database_open = false;
	std::string database_error;
	size_t cache_entries = 0;
};
EngineInfo engine_info();

// Empties the reading cache (MeCab results). Overrides are kept. Strings are analyzed again
// as they are next needed.
void engine_clear_cache();

// Groups reading-cache writes into one SQLite transaction for as long as the returned handle
// lives. Other threads' cache lookups wait meanwhile, so keep batches short. Empty without a cache.
std::shared_ptr<void> engine_cache_batch();

} // namespace jpnorm
