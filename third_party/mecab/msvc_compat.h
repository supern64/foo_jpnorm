// Force-included into every MeCab source (see mecab.vcxproj) so src/ stays unmodified.
#pragma once

// Upstream common.h maps WPATH -> WPATH_FORCE on MSVC but only defines WPATH_FORCE for GCC.
// Every file that uses it includes utils.h, which declares MeCab::Utf8ToWide.
#include <string>
namespace MeCab {
std::wstring Utf8ToWide(const std::string& input);
}
#define WPATH_FORCE(path) (MeCab::Utf8ToWide(path).c_str())

// dictionary.cpp uses std::binary_function without including <functional>.
#include <functional>
