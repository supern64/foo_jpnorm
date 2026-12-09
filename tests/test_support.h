#pragma once

#include "normalize/reader.h"

#include <filesystem>
#include <string>

// Shared helpers, defined in test_reader.cpp.
const jpnorm::Reader* test_reader(); // MeCab on _build\dict\ipadic, or null (message printed)
std::string to_utf8(const std::filesystem::path& p);
std::filesystem::path repo_root();
