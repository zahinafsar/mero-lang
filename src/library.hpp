#pragma once

#include <optional>
#include <string>
#include <vector>

namespace mero {

struct LibraryFile {
  std::string path;
  std::string text;
};

std::optional<LibraryFile> findLibrary(const std::string &name);
std::vector<std::string> libraryNames();

}
