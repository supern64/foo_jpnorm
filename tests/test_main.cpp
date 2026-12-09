#include "test.h"

#include <cstdio>
#include <cstring>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace test {

namespace {
int g_failures = 0;
const char* g_current = "";
}

std::vector<Case>& registry() {
	static std::vector<Case> r;
	return r;
}

void fail(const char* file, int line, const std::string& message) {
	++g_failures;
	const char* base = std::strrchr(file, '\\');
	std::printf("  FAIL %s (%s:%d)\n    %s\n", g_current, base ? base + 1 : file, line, message.c_str());
}

} // namespace test

// Usage: jpnorm_tests [substring-of-test-name]
// Tests named bench_* are slow benchmarks and only run when the filter names them.
int main(int argc, char** argv) {
	SetConsoleOutputCP(CP_UTF8);
	const char* filter = argc > 1 ? argv[1] : nullptr;

	int run = 0, failed_cases = 0;
	for (const auto& c : test::registry()) {
		if (filter && !std::strstr(c.name, filter)) continue;
		if (!filter && std::strncmp(c.name, "bench_", 6) == 0) continue;
		test::g_current = c.name;
		const int before = test::g_failures;
		c.fn();
		++run;
		if (test::g_failures != before) ++failed_cases;
	}
	std::printf("%d test cases, %d failed, %d failed checks\n", run, failed_cases, test::g_failures);
	return test::g_failures == 0 ? 0 : 1;
}
