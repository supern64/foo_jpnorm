#pragma once

#include "normalize/reader.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

namespace jpnorm {

class ReadingStore;

// A reading for a phrase wherever it appears (星街 -> ほしまち).
struct PhraseOverride {
	std::string phrase;
	std::string reading;
};

// A reading for one value of one field of one track (this song's title 黄金魂 -> おうごんソウル).
// `text` is the field value the override was made for: if the tag changes, it stops applying.
struct FieldOverride {
	std::string path;
	uint32_t subsong = 0;
	std::string field;
	std::string text;
	std::string reading;
};

// The user's reading overrides, kept in memory and written through to the ReadingStore.
// Readings may be kana, romaji or a mix. Thread-safe.
class Overrides {
public:
	// Loads from `store`; without one (tests) changes are kept in memory only.
	explicit Overrides(ReadingStore* store = nullptr);
	~Overrides();

	// ---- phrases: matched on width-folded text, longest first --------------------------------
	std::vector<PhraseOverride> phrases() const; // sorted by phrase
	// Adds or replaces. An empty reading removes the phrase. Returns false if nothing changed or
	// the phrase is empty after trimming.
	bool set_phrase(std::string_view phrase, std::string_view reading);
	bool remove_phrase(std::string_view phrase);

	// ---- field overrides ----------------------------------------------------------------------
	std::optional<std::string> field_reading(std::string_view path, uint32_t subsong, std::string_view field, std::string_view text) const;
	std::vector<FieldOverride> field_overrides() const;
	// Adds or replaces; an empty reading removes. Returns false if nothing changed.
	bool set_field(const FieldOverride& o);
	bool remove_field(std::string_view path, uint32_t subsong, std::string_view field, std::string_view text);
	// A file was moved or renamed: its overrides follow it. Returns how many moved.
	size_t move_path(std::string_view from, std::string_view to);
	bool has_field_overrides() const;

	// ---- TSV export / import ------------------------------------------------------------------
	// One override per line:
	//   phrase <TAB> 星街 <TAB> ほしまち
	//   field <TAB> path <TAB> subsong <TAB> field <TAB> text <TAB> reading
	// Tabs, newlines and backslashes inside values are written as \t \n \r \\. Lines starting
	// with # are comments.
	std::string export_tsv() const;
	struct ImportResult {
		size_t phrases = 0, fields = 0, skipped = 0;
		std::vector<std::string> changed_phrases; // for re-indexing
		std::vector<std::string> changed_paths;
	};
	// Merges into the current overrides (same keys are replaced).
	ImportResult import_tsv(std::string_view tsv);

	// ---- phrase matching (for OverridingReader) ---------------------------------------------------
	struct PhraseTable;
	std::shared_ptr<const PhraseTable> phrase_table() const;

	// The width-folded form phrases are matched on (NFKC + lowercase).
	static std::string fold_phrase(std::string_view phrase);

private:
	void rebuild_phrase_table_locked();

	ReadingStore* store_;
	mutable std::shared_mutex mutex_;
	std::vector<PhraseOverride> phrases_;
	std::vector<FieldOverride> fields_; // sorted by (path, subsong, field, text)
	std::shared_ptr<const PhraseTable> table_;
};

// Reader that applies phrase overrides in front of another reader: the text is split around
// the phrases, each phrase becomes one word with the user's reading (Morpheme::overridden), and
// only the text in between is analyzed by `inner`. That keeps the inner reader's cache free of
// override readings, so it stays valid when phrases change.
class OverridingReader final : public Reader {
public:
	OverridingReader(const Reader& inner, const Overrides& overrides) : inner_(inner), overrides_(overrides) {}
	std::vector<Morpheme> analyze(std::string_view utf8) const override;
	bool overrides(std::string_view utf8) const override;

private:
	const Reader& inner_;
	const Overrides& overrides_;
};

} // namespace jpnorm
