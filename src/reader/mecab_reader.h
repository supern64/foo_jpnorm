#pragma once

#include "normalize/reader.h"

#include <memory>
#include <string>

namespace MeCab {
class Model;
class Tagger;
}

namespace jpnorm {

// Reader backed by MeCab + a compiled IPADIC (see tools\build-dict.ps1). Thread-safe: the model
// is shared and each call gets its own lattice.
class MecabReader final : public Reader {
public:
	// dicdir: UTF-8 path of the folder holding sys.dic, dicrc and mecabrc. Non-ASCII is fine.
	// Returns null and sets `error` on failure.
	static std::unique_ptr<MecabReader> open(const std::string& dicdir, std::string& error);
	~MecabReader() override;

	std::vector<Morpheme> analyze(std::string_view utf8) const override;

private:
	MecabReader(MeCab::Model* model, MeCab::Tagger* tagger);
	MeCab::Model* model_;
	MeCab::Tagger* tagger_; // parse(Lattice*) is thread-safe
};

} // namespace jpnorm
