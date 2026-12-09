#include "stdafx.h"

#include "config.h"

#include <algorithm>

namespace jpnorm::config {

namespace {

// {6E1D0F3B-5A2C-4E1B-9C7D-2F8A4B6C1D01} .. {..0A}
constexpr GUID g(uint8_t n) { return { 0x6e1d0f3b, 0x5a2c, 0x4e1b, { 0x9c, 0x7d, 0x2f, 0x8a, 0x4b, 0x6c, 0x1d, n } }; }

const char* const kDefaultFields = "title; artist; album artist; album";

// Matching rules as a bit set; bit i set = rule i *differs* from its default, so new rules
// added later start at their defaults.
enum Rule : uint32_t { kRomajiSystems = 1, kLongVowels = 2, kEiAsE = 4, kVAsB = 8, kWoAsO = 16, kCollapseN = 32 };

cfg_string cfg_fields(g(1), kDefaultFields);
cfg_int cfg_rules_flipped(g(2), 0);
cfg_int cfg_double_click(g(3), (int)kDefaultDoubleClick);
cfg_int cfg_middle_click(g(4), (int)kDefaultMiddleClick);
// g(5) and g(9) held the Enter action under earlier defaults; a new key makes every install
// start from the current default ("Replace current playlist and play").
cfg_int cfg_enter(g(11), (int)kDefaultEnter);
cfg_string cfg_playlist(g(6), "Library Selection");
// g(7) held the limit when it defaulted to 30; a new key starts every install at 0 (off).
cfg_int cfg_auto_expand(g(12), (int64_t)kDefaultAutoExpand);
cfg_bool cfg_auto_send(g(8), false);
cfg_string cfg_editor_field(g(10), "");
cfg_bool cfg_reading_tooltip(g(13), true);

Action to_action(int64_t v, Action fallback) { return v >= 0 && v <= (int64_t)Action::ReplaceAndPlay ? (Action)v : fallback; }

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

} // namespace

const char* const kDefaultPlaylistName = "Library Selection";

std::vector<std::string> parse_fields(const std::string& text) {
	std::vector<std::string> out;
	size_t pos = 0;
	while (pos <= text.size()) {
		size_t end = text.find_first_of(";,\n", pos);
		if (end == std::string::npos) end = text.size();
		std::string f = text.substr(pos, end - pos);
		while (!f.empty() && is_space(f.back())) f.pop_back();
		size_t a = 0;
		while (a < f.size() && is_space(f[a])) ++a;
		f.erase(0, a);
		for (char& c : f)
			if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
		if (!f.empty() && std::find(out.begin(), out.end(), f) == out.end()) out.push_back(std::move(f));
		pos = end + 1;
	}
	return out;
}

std::string format_fields(const std::vector<std::string>& fields) {
	std::string out;
	for (const auto& f : fields) {
		if (!out.empty()) out += "; ";
		out += f;
	}
	return out;
}

const std::vector<std::string>& default_indexed_fields() {
	static const std::vector<std::string> v = parse_fields(kDefaultFields);
	return v;
}

std::vector<std::string> indexed_fields() {
	auto f = parse_fields(cfg_fields.get().c_str());
	return f.empty() ? default_indexed_fields() : f;
}

void set_indexed_fields(const std::vector<std::string>& fields) { cfg_fields = format_fields(fields).c_str(); }

Options match_options() {
	const uint32_t flipped = (uint32_t)cfg_rules_flipped.get();
	const Options d;
	Options o;
	o.romaji_systems = d.romaji_systems != !!(flipped & kRomajiSystems);
	o.long_vowels = d.long_vowels != !!(flipped & kLongVowels);
	o.ei_as_e = d.ei_as_e != !!(flipped & kEiAsE);
	o.v_as_b = d.v_as_b != !!(flipped & kVAsB);
	o.wo_as_o = d.wo_as_o != !!(flipped & kWoAsO);
	o.collapse_n = d.collapse_n != !!(flipped & kCollapseN);
	return o;
}

void set_match_options(const Options& o) {
	const Options d;
	uint32_t flipped = 0;
	if (o.romaji_systems != d.romaji_systems) flipped |= kRomajiSystems;
	if (o.long_vowels != d.long_vowels) flipped |= kLongVowels;
	if (o.ei_as_e != d.ei_as_e) flipped |= kEiAsE;
	if (o.v_as_b != d.v_as_b) flipped |= kVAsB;
	if (o.wo_as_o != d.wo_as_o) flipped |= kWoAsO;
	if (o.collapse_n != d.collapse_n) flipped |= kCollapseN;
	cfg_rules_flipped = flipped;
}

Action double_click_action() { return to_action(cfg_double_click.get(), kDefaultDoubleClick); }
Action middle_click_action() { return to_action(cfg_middle_click.get(), kDefaultMiddleClick); }
Action enter_action() { return to_action(cfg_enter.get(), kDefaultEnter); }
void set_actions(Action double_click, Action middle_click, Action enter) {
	cfg_double_click = (int)double_click;
	cfg_middle_click = (int)middle_click;
	cfg_enter = (int)enter;
}

std::string playlist_name() {
	std::string s = cfg_playlist.get().c_str();
	return s.empty() ? kDefaultPlaylistName : s;
}
void set_playlist_name(const std::string& name) { cfg_playlist = name.c_str(); }

size_t auto_expand_limit() {
	const int64_t v = cfg_auto_expand.get();
	return v < 0 ? 0 : (size_t)v;
}
void set_auto_expand_limit(size_t n) { cfg_auto_expand = (int64_t)n; }

bool auto_send() { return cfg_auto_send.get(); }
void set_auto_send(bool v) { cfg_auto_send = v; }

bool reading_tooltip() { return cfg_reading_tooltip.get(); }
void set_reading_tooltip(bool v) { cfg_reading_tooltip = v; }

std::string editor_field() { return cfg_editor_field.get().c_str(); }
void set_editor_field(const std::string& field) { cfg_editor_field = field.c_str(); }

} // namespace jpnorm::config
