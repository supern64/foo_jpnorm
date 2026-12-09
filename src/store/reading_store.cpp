#include "reading_store.h"

#include <sqlite3.h>

namespace jpnorm {

std::unique_ptr<ReadingStore> ReadingStore::open(const std::string& path_utf8, const std::string& dict_id, std::string& error) {
	sqlite3* db = nullptr;
	const int rc = sqlite3_open_v2(path_utf8.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr);
	if (rc != SQLITE_OK) {
		error = db ? sqlite3_errmsg(db) : sqlite3_errstr(rc);
		sqlite3_close(db);
		return nullptr;
	}
	std::unique_ptr<ReadingStore> store(new ReadingStore(db));
	if (!store->init(dict_id, error)) return nullptr;
	return store;
}

ReadingStore::ReadingStore(sqlite3* db) : db_(db) {}

ReadingStore::~ReadingStore() {
	sqlite3_finalize(get_);
	sqlite3_finalize(put_);
	sqlite3_close(db_);
}

bool ReadingStore::exec(const char* sql) { return sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) == SQLITE_OK; }

bool ReadingStore::init(const std::string& dict_id, std::string& error) {
	sqlite3_busy_timeout(db_, 2000);
	exec("PRAGMA journal_mode=WAL");
	exec("PRAGMA synchronous=NORMAL");
	if (!exec("CREATE TABLE IF NOT EXISTS meta(key TEXT PRIMARY KEY, value TEXT NOT NULL)") ||
		!exec("CREATE TABLE IF NOT EXISTS reading_cache(text TEXT PRIMARY KEY, morphemes BLOB NOT NULL) WITHOUT ROWID") ||
		!exec("CREATE TABLE IF NOT EXISTS phrase_overrides(phrase TEXT PRIMARY KEY, reading TEXT NOT NULL) WITHOUT ROWID") ||
		!exec("CREATE TABLE IF NOT EXISTS field_overrides(path TEXT NOT NULL, subsong INTEGER NOT NULL, field TEXT NOT NULL, "
			"text TEXT NOT NULL, reading TEXT NOT NULL, PRIMARY KEY(path, subsong, field, text)) WITHOUT ROWID")) {
		error = sqlite3_errmsg(db_);
		return false;
	}

	std::string stored;
	sqlite3_stmt* st = nullptr;
	if (sqlite3_prepare_v2(db_, "SELECT value FROM meta WHERE key='dict_id'", -1, &st, nullptr) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) {
		stored = reinterpret_cast<const char*>(sqlite3_column_text(st, 0));
	}
	sqlite3_finalize(st);

	if (stored != dict_id) {
		exec("DELETE FROM reading_cache");
		st = nullptr;
		sqlite3_prepare_v2(db_, "INSERT OR REPLACE INTO meta(key, value) VALUES('dict_id', ?)", -1, &st, nullptr);
		sqlite3_bind_text(st, 1, dict_id.data(), (int)dict_id.size(), SQLITE_TRANSIENT);
		sqlite3_step(st);
		sqlite3_finalize(st);
	}

	if (sqlite3_prepare_v2(db_, "SELECT morphemes FROM reading_cache WHERE text=?", -1, &get_, nullptr) != SQLITE_OK ||
		sqlite3_prepare_v2(db_, "INSERT OR REPLACE INTO reading_cache(text, morphemes) VALUES(?, ?)", -1, &put_, nullptr) != SQLITE_OK) {
		error = sqlite3_errmsg(db_);
		return false;
	}
	return true;
}

std::optional<std::string> ReadingStore::get_cached(std::string_view text) {
	std::lock_guard lock(mutex_);
	sqlite3_reset(get_);
	sqlite3_bind_text(get_, 1, text.data(), (int)text.size(), SQLITE_STATIC);
	std::optional<std::string> out;
	if (sqlite3_step(get_) == SQLITE_ROW) {
		const void* blob = sqlite3_column_blob(get_, 0);
		const int n = sqlite3_column_bytes(get_, 0);
		out.emplace(static_cast<const char*>(blob), (size_t)n);
	}
	sqlite3_reset(get_);
	sqlite3_clear_bindings(get_);
	return out;
}

void ReadingStore::put_cached(std::string_view text, std::string_view value) {
	std::lock_guard lock(mutex_);
	sqlite3_reset(put_);
	sqlite3_bind_text(put_, 1, text.data(), (int)text.size(), SQLITE_STATIC);
	sqlite3_bind_blob(put_, 2, value.data(), (int)value.size(), SQLITE_STATIC);
	sqlite3_step(put_);
	sqlite3_reset(put_);
	sqlite3_clear_bindings(put_);
}

void ReadingStore::clear_cache() {
	std::lock_guard lock(mutex_);
	exec("DELETE FROM reading_cache");
}

size_t ReadingStore::cache_size() {
	std::lock_guard lock(mutex_);
	sqlite3_stmt* st = nullptr;
	size_t n = 0;
	if (sqlite3_prepare_v2(db_, "SELECT COUNT(*) FROM reading_cache", -1, &st, nullptr) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW) {
		n = (size_t)sqlite3_column_int64(st, 0);
	}
	sqlite3_finalize(st);
	return n;
}

namespace {
std::string column_text(sqlite3_stmt* st, int col) {
	const auto* p = reinterpret_cast<const char*>(sqlite3_column_text(st, col));
	return p ? std::string(p, (size_t)sqlite3_column_bytes(st, col)) : std::string();
}
} // namespace

void ReadingStore::run(const char* sql, const char* types, std::initializer_list<std::string_view> texts, std::initializer_list<int64_t> ints) {
	std::lock_guard lock(mutex_);
	sqlite3_stmt* st = nullptr;
	if (sqlite3_prepare_v2(db_, sql, -1, &st, nullptr) != SQLITE_OK) return;
	auto t = texts.begin();
	auto n = ints.begin();
	for (int i = 0; types[i]; ++i) {
		if (types[i] == '#') sqlite3_bind_int64(st, i + 1, *n++);
		else {
			sqlite3_bind_text(st, i + 1, t->data(), (int)t->size(), SQLITE_TRANSIENT);
			++t;
		}
	}
	sqlite3_step(st);
	sqlite3_finalize(st);
}

std::vector<ReadingStore::PhraseRow> ReadingStore::load_phrases() {
	std::lock_guard lock(mutex_);
	std::vector<PhraseRow> out;
	sqlite3_stmt* st = nullptr;
	if (sqlite3_prepare_v2(db_, "SELECT phrase, reading FROM phrase_overrides", -1, &st, nullptr) == SQLITE_OK) {
		while (sqlite3_step(st) == SQLITE_ROW) out.push_back({ column_text(st, 0), column_text(st, 1) });
	}
	sqlite3_finalize(st);
	return out;
}

std::vector<ReadingStore::FieldRow> ReadingStore::load_field_overrides() {
	std::lock_guard lock(mutex_);
	std::vector<FieldRow> out;
	sqlite3_stmt* st = nullptr;
	if (sqlite3_prepare_v2(db_, "SELECT path, subsong, field, text, reading FROM field_overrides", -1, &st, nullptr) == SQLITE_OK) {
		while (sqlite3_step(st) == SQLITE_ROW) {
			out.push_back({ column_text(st, 0), (uint32_t)sqlite3_column_int64(st, 1), column_text(st, 2), column_text(st, 3), column_text(st, 4) });
		}
	}
	sqlite3_finalize(st);
	return out;
}

void ReadingStore::put_phrase(std::string_view phrase, std::string_view reading) {
	run("INSERT OR REPLACE INTO phrase_overrides(phrase, reading) VALUES(?, ?)", "ss", { phrase, reading });
}

void ReadingStore::delete_phrase(std::string_view phrase) {
	run("DELETE FROM phrase_overrides WHERE phrase=?", "s", { phrase });
}

void ReadingStore::put_field_override(const FieldRow& r) {
	run("INSERT OR REPLACE INTO field_overrides(path, subsong, field, text, reading) VALUES(?, ?, ?, ?, ?)", "s#sss",
		{ r.path, r.field, r.text, r.reading }, { (int64_t)r.subsong });
}

void ReadingStore::delete_field_override(std::string_view path, uint32_t subsong, std::string_view field, std::string_view text) {
	run("DELETE FROM field_overrides WHERE path=? AND subsong=? AND field=? AND text=?", "s#ss", { path, field, text }, { (int64_t)subsong });
}

void ReadingStore::move_field_overrides(std::string_view from_path, std::string_view to_path) {
	run("UPDATE OR REPLACE field_overrides SET path=? WHERE path=?", "ss", { to_path, from_path });
}

ReadingStore::Batch::Batch(ReadingStore& store) : store_(store) {
	store_.mutex_.lock(); // held for the whole batch so other threads' writes do not interleave
	if (store_.batch_depth_++ == 0) store_.exec("BEGIN");
}

ReadingStore::Batch::~Batch() {
	if (--store_.batch_depth_ == 0) store_.exec("COMMIT");
	store_.mutex_.unlock();
}

} // namespace jpnorm
