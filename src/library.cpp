#include "library.hpp"

namespace mero {

namespace {

#include "library.inc"

}

std::optional<LibraryFile> findLibrary(const std::string &name) {
  for (const auto &[known, text] : libraryFiles) {
    if (name == known) {
      return LibraryFile{"<mero:" + name + ">", text};
    }
  }
  return std::nullopt;
}

std::vector<std::string> libraryNames() {
  std::vector<std::string> names;
  for (const auto &[name, text] : libraryFiles) {
    names.push_back(name);
  }
  return names;
}

}
