#pragma once

#include "ast.hpp"

#include <filesystem>
#include <map>
#include <vector>

namespace trust {

using Overlay = std::map<std::filesystem::path, std::string>;

bool isSourceFile(const std::filesystem::path &path);
std::vector<std::filesystem::path> findSources(const std::vector<std::string> &paths);
Program load(const std::filesystem::path &input, std::vector<SourceFile> &sources, bool isWeb,
             const Overlay &overlay = {});

}
