#pragma once

// The Media Library, indexed for Japanese-aware search.
//
// A background thread keeps a KeyIndex in step with the library: one slot per track, holding
// the normalized keys of its indexed fields. Library callbacks (main thread) only queue work;
// tag reading and MeCab run on the worker, so the UI never waits for indexing.

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace jpnorm {

class LibraryIndex {
public:
	static LibraryIndex& get();

	void start(); // main thread, from initquit::on_init
	void stop();  // main thread, from initquit::on_quit; joins the worker and drops all handles

	// True once the first full pass over the library has finished.
	bool ready() const;
	size_t track_count() const;
	size_t string_count() const; // unique field values

	// Re-indexes the whole library with the current fields and matching rules (main thread).
	void rebuild();

	// Tracks matching `filter`, in no particular order. Call from the main thread.
	//  - empty filter: every indexed track
	//  - foobar2000 query syntax (see query_syntax.h): evaluated by search_filter_manager; if the
	//    query is invalid it is searched as plain text instead
	//  - anything else: the Japanese matcher (all words must match some indexed field)
	// Before ready(), results cover the tracks indexed so far.
	metadb_handle_list search(const char* filter, abort_callback& abort) const;

	// After overrides change (any thread). The work is queued; listeners are told when done.
	void reindex(metadb_handle_list_cref items);           // field overrides of these tracks
	void reindex_paths(std::vector<std::string> paths);    // field overrides of these files
	void phrases_changed(std::vector<std::string> phrases); // phrase overrides added/edited/removed

	// Number of indexed tracks with a field value containing `phrase` (width-folded match).
	size_t count_tracks_containing(std::string_view phrase) const;

	// Called on the main thread after the index content changes (coalesced). Returns an id for
	// remove_listener.
	using Listener = std::function<void()>;
	uint32_t add_listener(Listener fn);
	void remove_listener(uint32_t id);


private:
	LibraryIndex();
	struct Impl;
	Impl* impl_;
};

} // namespace jpnorm
