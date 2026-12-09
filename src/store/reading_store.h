#pragma once

#include <cstdint>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct sqlite3;
struct sqlite3_stmt;

namespace jpnorm {

// SQLite database in the profile folder (<profile>\jpnorm\readings.db).
// Holds the reading cache (analyzed text -> serialized morphemes) and the user's reading
// overrides. Thread-safe (one connection behind a mutex). Only the cache is cleared when the
// dictionary changes; overrides are the user's data and are kept.
class ReadingStore {
public:
	// dict_id identifies the dictionary and the serialization format. When it differs from the
	// one stored in the database, the cache is emptied (its readings came from another dictionary).
	static std::unique_ptr<ReadingStore> open(const std::string& path_utf8, const std::string& dict_id, std::string& error);
	~ReadingStore();

	std::optional<std::string> get_cached(std::string_view text);
	void put_cached(std::string_view text, std::string_view value);
	void clear_cache();
	size_t cache_size();

	// Reading overrides (see overrides.h). Rows are written one at a time; they are few.
	struct PhraseRow {
		std::string phrase, reading;
	};
	struct FieldRow {
		std::string path;
		uint32_t subsong = 0;
		std::string field, text, reading;
	};
	std::vector<PhraseRow> load_phrases();
	std::vector<FieldRow> load_field_overrides();
	void put_phrase(std::string_view phrase, std::string_view reading);
	void delete_phrase(std::string_view phrase);
	void put_field_override(const FieldRow& row);
	void delete_field_override(std::string_view path, uint32_t subsong, std::string_view field, std::string_view text);
	void move_field_overrides(std::string_view from_path, std::string_view to_path);

	// Groups writes into one transaction; much faster when indexing a whole library.
	class Batch {
	public:
		explicit Batch(ReadingStore& store);
		~Batch();
		Batch(const Batch&) = delete;
		Batch& operator=(const Batch&) = delete;
	private:
		ReadingStore& store_;
	};

private:
	explicit ReadingStore(sqlite3* db);
	bool init(const std::string& dict_id, std::string& error);
	bool exec(const char* sql);
	// Runs one statement with text parameters (an int64 for each "#" in `types`, text for "s").
	void run(const char* sql, const char* types, std::initializer_list<std::string_view> texts, std::initializer_list<int64_t> ints = {});

	sqlite3* db_ = nullptr;
	sqlite3_stmt* get_ = nullptr;
	sqlite3_stmt* put_ = nullptr;
	std::recursive_mutex mutex_;
	int batch_depth_ = 0;
};

} // namespace jpnorm
