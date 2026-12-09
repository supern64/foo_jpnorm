#pragma once

// Minimal self-contained test framework: TEST(name) { CHECK(...); CHECK_EQ(a, b); }

#include <functional>
#include <sstream>
#include <string>
#include <vector>

namespace test {

struct Case {
	const char* name;
	void (*fn)();
};

std::vector<Case>& registry();
void fail(const char* file, int line, const std::string& message);

struct Registrar {
	Registrar(const char* name, void (*fn)()) { registry().push_back({ name, fn }); }
};

template <typename T>
std::string show(const T& v) {
	std::ostringstream ss;
	ss << v;
	return ss.str();
}
inline std::string show(const std::string& v) { return "\"" + v + "\""; }
inline std::string show(const char* v) { return show(std::string(v)); }
inline std::string show(char32_t v) {
	std::ostringstream ss;
	ss << "U+" << std::hex << std::uppercase << (unsigned long)v;
	return ss.str();
}

} // namespace test

#define TEST(name)                                                   \
	static void name();                                              \
	static const ::test::Registrar name##_registrar(#name, &name);   \
	static void name()

#define CHECK(cond)                                                                  \
	do {                                                                             \
		if (!(cond)) ::test::fail(__FILE__, __LINE__, "CHECK(" #cond ") failed");    \
	} while (0)

#define CHECK_MSG(cond, msg)                                                         \
	do {                                                                             \
		if (!(cond)) ::test::fail(__FILE__, __LINE__, std::string(msg));             \
	} while (0)

#define CHECK_EQ(a, b)                                                                       \
	do {                                                                                     \
		const auto& a_ = (a);                                                                \
		const auto& b_ = (b);                                                                \
		if (!(a_ == b_))                                                                     \
			::test::fail(__FILE__, __LINE__,                                                 \
				"CHECK_EQ(" #a ", " #b ") failed: " + ::test::show(a_) + " != " + ::test::show(b_)); \
	} while (0)
