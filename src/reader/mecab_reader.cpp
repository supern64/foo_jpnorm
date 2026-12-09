#include "mecab_reader.h"

#include <mecab.h>

namespace jpnorm {

namespace {

// IPADIC feature CSV: 品詞,細分類1,細分類2,細分類3,活用型,活用形,原形,読み,発音
// Unknown words have only the first 7 fields. Fields never contain commas.
void parse_feature(const char* feature, Morpheme& m) {
	if (!feature) return;
	int field = 0;
	const char* start = feature;
	for (const char* p = feature;; ++p) {
		if (*p == ',' || *p == '\0') {
			std::string_view value(start, p - start);
			if (value != "*") {
				if (field == 7) m.reading = value;
				else if (field == 8) m.pronunciation = value;
			}
			++field;
			if (*p == '\0') break;
			start = p + 1;
		}
	}
}

} // namespace

std::unique_ptr<MecabReader> MecabReader::open(const std::string& dicdir, std::string& error) {
	// Explicit rcfile: never consult HOME, MECABRC or the registry. MeCab opens these through
	// UTF-8 -> UTF-16 (built with _UNICODE), so paths with Japanese characters work.
	std::string rc = dicdir + "\\mecabrc";
	std::string argv0 = "mecab", r = "-r", d = "-d", dir = dicdir;
	char* argv[] = { argv0.data(), r.data(), rc.data(), d.data(), dir.data() };
	MeCab::Model* model = MeCab::createModel(5, argv);
	if (!model) {
		error = MeCab::getLastError();
		return nullptr;
	}
	MeCab::Tagger* tagger = model->createTagger();
	if (!tagger) {
		error = MeCab::getLastError();
		delete model;
		return nullptr;
	}
	return std::unique_ptr<MecabReader>(new MecabReader(model, tagger));
}

MecabReader::MecabReader(MeCab::Model* model, MeCab::Tagger* tagger) : model_(model), tagger_(tagger) {}

MecabReader::~MecabReader() {
	delete tagger_;
	delete model_;
}

std::vector<Morpheme> MecabReader::analyze(std::string_view utf8) const {
	std::vector<Morpheme> out;
	if (utf8.empty()) return out;

	const std::string text(utf8); // the lattice keeps a pointer to it
	std::unique_ptr<MeCab::Lattice> lattice(model_->createLattice());
	if (!lattice) return out;
	lattice->set_sentence(text.c_str(), text.size());
	if (!tagger_->parse(lattice.get())) return out;

	for (const MeCab::Node* n = lattice->bos_node(); n; n = n->next) {
		if (n->stat == MECAB_BOS_NODE || n->stat == MECAB_EOS_NODE) continue;
		Morpheme m;
		m.surface.assign(n->surface, n->length);
		parse_feature(n->feature, m);
		out.push_back(std::move(m));
	}
	return out;
}

} // namespace jpnorm
