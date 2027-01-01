#pragma once

#include "ast.hpp"
#include "target.hpp"

#include <string>
#include <vector>

namespace trust {

enum class BuildMode {
  Debug,
  Release,
  ReleaseFast,
};

struct CodegenOptions {
  BuildMode mode = BuildMode::Debug;
  bool tuneForHost = false;
  bool keepsLines = false;
  Target target;
  std::vector<SourceFile> sources;
  std::string objectPath;
};

void generateObject(const Program &program, const CodegenOptions &options);

}
