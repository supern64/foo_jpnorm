#pragma once

#include "normalize/options.h"

#include <string>
#include <vector>

// Global settings, edited on the Preferences pages (Media Library > Album List (JP)).
// Stored in foobar2000's configuration. Getters are thread-safe.
namespace jpnorm::config {

// Meta fields whose values are indexed for the filter (multi-value fields: every value).
std::vector<std::string> indexed_fields();
void set_indexed_fields(const std::vector<std::string>& fields);
const std::vector<std::string>& default_indexed_fields();
// "title; artist" <-> {"title", "artist"} (trimmed, lowercase, duplicates and empties dropped).
std::vector<std::string> parse_fields(const std::string& text);
std::string format_fields(const std::vector<std::string>& fields);

// Loose-matching rules.
Options match_options();
void set_match_options(const Options& o);

// What a tree action does with the node's tracks.
enum class Action : int {
	SendAndPlay = 0, // send to the panel playlist and play
	Send = 1,        // send to the panel playlist
	Add = 2,         // add to the active playlist
	Expand = 3,      // expand / collapse the node (double-click and Enter)
	None = 4,        // nothing (middle-click)
	Replace = 5,     // replace the contents of the active playlist
	ReplaceAndPlay = 6, // replace the contents of the active playlist and play it
};
Action double_click_action();
Action middle_click_action();
Action enter_action();
void set_actions(Action double_click, Action middle_click, Action enter);
// Shift+Enter always adds to the active playlist.
constexpr Action kDefaultDoubleClick = Action::SendAndPlay, kDefaultMiddleClick = Action::Add, kDefaultEnter = Action::ReplaceAndPlay;

// Playlist the Send actions replace ("Library Selection").
std::string playlist_name();
void set_playlist_name(const std::string& name);
extern const char* const kDefaultPlaylistName;

// Filter results with this many tracks or fewer are shown fully expanded (0 = never).
size_t auto_expand_limit();
void set_auto_expand_limit(size_t n);
constexpr size_t kDefaultAutoExpand = 0;

// Selecting a node with the mouse or keyboard sends it to the panel playlist.
bool auto_send();
void set_auto_send(bool v);

// Hovering a node shows a tooltip with its reading and romaji.
bool reading_tooltip();
void set_reading_tooltip(bool v);

// Field shown by the reading editor's Fields tab ("" = all fields).
std::string editor_field();
void set_editor_field(const std::string& field);

} // namespace jpnorm::config
