#pragma once

#include "ast.hpp"

#include <filesystem>
#include <vector>

namespace trust {

Program load(const std::filesystem::path &input, std::vector<SourceFile> &sources, bool isWeb);

}
