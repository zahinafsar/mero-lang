#pragma once

#include "ast.hpp"

#include <filesystem>
#include <map>
#include <vector>

namespace mero {

using Overlay = std::map<std::filesystem::path, std::string>;

bool isLibraryGlobal(const std::string &file, const std::string &name);
bool isSourceFile(const std::filesystem::path &path);
std::vector<std::filesystem::path> findSources(const std::vector<std::string> &paths);
Program load(const std::filesystem::path &input, std::vector<SourceFile> &sources, bool isWeb,
             const Overlay &overlay = {});

}
