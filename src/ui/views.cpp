#include "stdafx.h"

#include "views.h"

#include <map>

namespace jpnorm {

namespace {

#define TRACK_LEVEL "[[%discnumber%.]%tracknumber%. ][%track artist% - ]%title%"

// The same patterns as Album List's defaults. Stored as "name\tpattern" lines.
// %relative_path% is the path below the Media Library folder (see the panel's LibraryPathHook).
const char kDefaultViews[] =
	"by album\t%album%[ '['%album artist%']']|" TRACK_LEVEL "\n"
	"by artist\t%<artist>%|%album%|" TRACK_LEVEL "\n"
	"by artist/album\t[%album artist% - ]['['%year%']' ]%album%|" TRACK_LEVEL "\n"
	"by genre\t%<genre>%|[%album artist% - ]%album%|" TRACK_LEVEL "\n"
	"by year\t%year%|[%album artist% - ]%album%|" TRACK_LEVEL "\n"
	"by folder structure\t$replace(%relative_path%,\\,|)\n";

// Defaults of earlier versions. A stored view with one of these exact name/pattern pairs was
// never edited, so it is moved to the current default pattern.
const char kOldDefaultViews[] =
	"by artist\t%<artist>%|[%album%|]" TRACK_LEVEL "\n"
	"by artist/album\t%album artist%|%album%|" TRACK_LEVEL "\n"
	"by genre\t%<genre>%|%album artist%|%album%|" TRACK_LEVEL "\n"
	"by year\t%date%|%album artist% - %album%|" TRACK_LEVEL "\n"
	"by folder structure\t$replace(%path%,\\,|)\n";

// {4AB7E3E2-C27C-4B83-9D4A-9818F0DA36E9}
constexpr GUID guid_cfg_views = { 0x4ab7e3e2, 0xc27c, 0x4b83, { 0x9d, 0x4a, 0x98, 0x18, 0xf0, 0xda, 0x36, 0xe9 } };
cfg_string cfg_views(guid_cfg_views, kDefaultViews);

std::map<uint32_t, std::function<void()>> g_listeners;
uint32_t g_next_listener = 1;

std::vector<View> parse(const std::string& all) {
	std::vector<View> out;
	size_t start = 0;
	while (start < all.size()) {
		size_t end = all.find('\n', start);
		if (end == std::string::npos) end = all.size();
		const std::string line = all.substr(start, end - start);
		const size_t tab = line.find('\t');
		if (tab != std::string::npos && tab > 0) out.push_back({ line.substr(0, tab), line.substr(tab + 1) });
		start = end + 1;
	}
	return out;
}

} // namespace

const char* const kDefaultViewName = "by artist/album";

std::vector<View> get_views() {
	std::vector<View> out = parse(cfg_views.get().c_str());
	bool migrated = false;
	const std::vector<View> old = parse(kOldDefaultViews), now = parse(kDefaultViews);
	for (View& v : out) {
		for (const View& o : old) {
			if (v.name != o.name || v.pattern != o.pattern) continue;
			for (const View& n : now)
				if (n.name == v.name) v.pattern = n.pattern;
			migrated = true;
		}
	}
	if (migrated) {
		std::string all;
		for (const auto& v : out) all += v.name + "\t" + v.pattern + "\n";
		cfg_views = all.c_str();
	}
	if (out.empty()) out = now;
	return out;
}

std::vector<View> default_views() { return parse(kDefaultViews); }

void set_views(const std::vector<View>& views) {
	std::string all;
	for (const auto& v : views) all += v.name + "\t" + v.pattern + "\n";
	cfg_views = all.c_str();
	const auto copy = g_listeners; // a listener may remove itself
	for (const auto& [id, fn] : copy) fn();
}

uint32_t add_views_listener(std::function<void()> fn) {
	const uint32_t id = g_next_listener++;
	g_listeners.emplace(id, std::move(fn));
	return id;
}

void remove_views_listener(uint32_t id) { g_listeners.erase(id); }

} // namespace jpnorm
