#include "cached_reader.h"

#include "reading_store.h"

namespace jpnorm {

namespace {
// ASCII unit / record separators; they never occur in analyzer output.
constexpr char kField = '\x1F';
constexpr char kRecord = '\x1E';
} // namespace

std::string CachedReader::serialize(const std::vector<Morpheme>& morphemes) {
	std::string out;
	for (const auto& m : morphemes) {
		out += m.surface;
		out += kField;
		out += m.reading;
		out += kField;
		out += m.pronunciation;
		out += kRecord;
	}
	return out;
}

std::vector<Morpheme> CachedReader::deserialize(std::string_view data) {
	std::vector<Morpheme> out;
	size_t pos = 0;
	while (pos < data.size()) {
		size_t end = data.find(kRecord, pos);
		if (end == std::string_view::npos) end = data.size();
		const std::string_view rec = data.substr(pos, end - pos);
		Morpheme m;
		const size_t a = rec.find(kField);
		const size_t b = a == std::string_view::npos ? a : rec.find(kField, a + 1);
		if (a == std::string_view::npos || b == std::string_view::npos) return {}; // corrupt: re-analyze
		m.surface = rec.substr(0, a);
		m.reading = rec.substr(a + 1, b - a - 1);
		m.pronunciation = rec.substr(b + 1);
		out.push_back(std::move(m));
		pos = end + 1;
	}
	return out;
}

std::vector<Morpheme> CachedReader::analyze(std::string_view utf8) const {
	if (auto hit = store_.get_cached(utf8)) {
		auto m = deserialize(*hit);
		if (!m.empty() || hit->empty()) return m;
	}
	std::vector<Morpheme> m = inner_.analyze(utf8);
	store_.put_cached(utf8, serialize(m));
	return m;
}

} // namespace jpnorm
