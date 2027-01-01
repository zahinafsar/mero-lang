#pragma once

#include "ast.hpp"
#include "target.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace trust {

enum class OutputKind {
  Program,
  StaticLibrary,
  SharedLibrary,
};

struct LinkOptions {
  std::filesystem::path output;
  OutputKind kind = OutputKind::Program;
  bool isTargetChosen = false;
  bool keepsDebugInfo = false;
  Target target = hostTarget();
  std::vector<std::string> folders;
  std::vector<std::string> objects;
};

std::string outputName(const std::string &name, OutputKind kind, const Target &target);
void link(const std::string &object, const LinkOptions &options, const Program &program);

}
