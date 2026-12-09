// Replaces the parts of upstream libmecab.cpp that MeCab's other sources depend on. We do not
// build libmecab.cpp itself: it defines DllMain (we are linked into another DLL) and the C API
// (we use the C++ API).
#include <windows.h>

#include <cstring>

// utils.cpp: last-resort mecabrc lookup next to libmecab.dll. We always pass an explicit
// rcfile, so a null module handle is fine.
HINSTANCE DllInstance = 0;

// tagger.cpp: per-thread "last error" string for createModel/createTagger failures.
// Upstream keeps it in TLS allocated from DllMain; thread_local does the same job.
namespace {
constexpr size_t kErrorBufferSize = 256;
thread_local char g_error[kErrorBufferSize] = "Unknown Error";
} // namespace

const char* getGlobalError() { return g_error; }

void setGlobalError(const char* str) {
	std::strncpy(g_error, str ? str : "", kErrorBufferSize - 1);
	g_error[kErrorBufferSize - 1] = '\0';
}
