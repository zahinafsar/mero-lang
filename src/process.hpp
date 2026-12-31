#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace trust {

std::filesystem::path executablePath();
int runCommand(const std::vector<std::string> &command);

}
