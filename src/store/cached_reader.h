#pragma once

#include "normalize/reader.h"

#include <string>

namespace jpnorm {

class ReadingStore;

// Reader that answers from the ReadingStore cache and only calls the wrapped reader on a miss.
// Both must outlive it.
class CachedReader final : public Reader {
public:
	CachedReader(const Reader& inner, ReadingStore& store) : inner_(inner), store_(store) {}
	std::vector<Morpheme> analyze(std::string_view utf8) const override;

	// Bump when the serialized form changes; part of the dict_id the store is opened with.
	static constexpr const char* kFormat = "m1";
	static std::string serialize(const std::vector<Morpheme>& morphemes);
	static std::vector<Morpheme> deserialize(std::string_view data);

private:
	const Reader& inner_;
	ReadingStore& store_;
};

} // namespace jpnorm
