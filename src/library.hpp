#pragma once

#include <optional>
#include <string>
#include <vector>

namespace trust {

struct LibraryFile {
  std::string path;
  std::string text;
};

std::optional<LibraryFile> findLibrary(const std::string &name);
std::vector<std::string> libraryNames();

}
