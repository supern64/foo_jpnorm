#pragma once

#include <string>
#include <string_view>

namespace jpnorm {

// What the filter reads a piece of text as, without field overrides (phrases and dictionary).
struct AutoReading {
	std::string reading; // hiragana where known; empty when the text is matched only as written
	const char* source;  // "Phrase", "Dictionary", "As written", ...
};
AutoReading auto_reading(const std::string& text);

// Hepburn romaji of a reading for display (kana converted, anything else kept as written).
std::string display_romaji(std::string_view reading);

// Opens the "Japanese readings" window for these tracks, or brings the open one to the front
// showing them. With no tracks it opens on the Phrases tab. Main thread only.
void open_reading_editor(metadb_handle_list_cref tracks);

// Export / import all phrase and field overrides as TSV, asking for a file. Import reports the
// result and re-indexes what changed; returns true if anything changed.
void export_overrides(HWND owner);
bool import_overrides(HWND owner);

} // namespace jpnorm
