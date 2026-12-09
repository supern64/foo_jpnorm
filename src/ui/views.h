#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace jpnorm {

// Named view patterns shared by every panel, like Album List's "View" list.
// Stored in foobar2000's configuration; edited in Preferences.
struct View {
	std::string name;
	std::string pattern; // titleformat; '|' separates tree levels; %<field>% = one path per value
};

std::vector<View> get_views();
void set_views(const std::vector<View>& views); // main thread; tells the listeners
std::vector<View> default_views();

// Called on the main thread after set_views(). Returns an id for remove_views_listener.
uint32_t add_views_listener(std::function<void()> fn);
void remove_views_listener(uint32_t id);

// The view used by a new panel.
extern const char* const kDefaultViewName;

} // namespace jpnorm
