#pragma once

#include "normalizer.h"

#include <cstdint>
#include <functional>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace jpnorm {

// Search index over "slots" (tracks), each holding a few field values (title, artist, ...).
// Field values are interned: an artist shared by 200 tracks is normalized and stored once,
// and a query word is tested once per unique string, not once per track.
//
// Thread-safety: any number of concurrent search() calls; set()/erase() may run on another
// thread at the same time. Key computation (MeCab) happens outside the lock.
class KeyIndex {
public:
	using KeyFn = std::function<FieldKeys(std::string_view)>;
	explicit KeyIndex(KeyFn key_fn) : key_fn_(std::move(key_fn)) {}

	// Replaces the values of `slot` (slots are small dense integers chosen by the caller).
	void set(uint32_t slot, const std::vector<std::string>& values);
	void erase(uint32_t slot);
	void clear();

	// Slots matching every token (ascending). An empty query returns every slot.
	std::vector<uint32_t> search(const std::vector<QueryToken>& query) const;

	// Recomputes the keys of every indexed string for which `pred` is true (after the readings
	// of some text changed, e.g. a phrase override). Returns how many were recomputed.
	using TextPred = std::function<bool(const std::string&)>;
	size_t rekey(const TextPred& pred);

	// Number of slots holding at least one string for which `pred` is true.
	size_t count_slots(const TextPred& pred) const;

	// Field keys of one unique string, if indexed (for tooltips / diagnostics).
	bool keys_of(std::string_view text, FieldKeys& out) const;

	size_t slot_count() const;
	size_t string_count() const;

private:
	struct Str {
		std::string text;
		FieldKeys keys;
		uint32_t refs = 0;
	};

	uint32_t intern_locked(const std::string& text, FieldKeys&& keys);
	void release_locked(uint32_t id);
	void erase_locked(uint32_t slot);

	KeyFn key_fn_;
	mutable std::shared_mutex mutex_;
	std::vector<Str> strings_;
	std::vector<uint32_t> free_strings_;
	std::unordered_map<std::string, uint32_t> by_text_;
	std::vector<std::vector<uint32_t>> slots_; // slot -> string ids
	std::vector<uint8_t> used_;
	size_t used_count_ = 0;
};

} // namespace jpnorm
