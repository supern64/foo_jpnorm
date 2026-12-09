#include "stdafx.h"
#include "version.h"

#include "index/library_index.h"

DECLARE_COMPONENT_VERSION(
	JPNORM_NAME,
	JPNORM_VERSION,
	"Album List style panel whose filter matches Japanese text across hiragana, katakana, romaji and kanji readings.\n\n"
	"Uses MeCab 0.996 with IPADIC 2.7.0 for kanji readings, SQLite, the foobar2000 SDK and WTL."
);

// Stops the DLL from being renamed or loaded twice.
VALIDATE_COMPONENT_FILENAME(JPNORM_DLL);

namespace {

class InitQuit : public initquit {
public:
	void on_init() override {
		FB2K_console_formatter() << JPNORM_NAME " " JPNORM_VERSION " loaded";
		jpnorm::LibraryIndex::get().start();
	}
	void on_quit() override { jpnorm::LibraryIndex::get().stop(); }
};

FB2K_SERVICE_FACTORY(InitQuit);

} // namespace
