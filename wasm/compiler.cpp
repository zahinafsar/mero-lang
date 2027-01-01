#include "../src/checker.hpp"
#include "../src/codegen.hpp"
#include "../src/modules.hpp"

#include <emscripten/emscripten.h>

#include <iostream>

namespace {

bool compile(const char *input, trust::BuildMode mode) {
  std::vector<trust::SourceFile> sources;
  try {
    trust::Program program = trust::load(input, sources, true);
    if (!program.errors.empty() || !trust::check(program, sources)) {
      for (const trust::CompileError &error : program.errors) {
        std::cerr << trust::formatError(sources[error.span.file], error);
      }
      std::cerr << std::flush;
      return false;
    }
    trust::CodegenOptions options;
    options.mode = mode;
    options.sources = sources;
    options.objectPath = "/tmp/program.wasm";
    trust::generateObject(program, options);
    return true;
  } catch (const trust::CompileError &error) {
    std::cerr << trust::formatError(sources[error.span.file], error) << std::flush;
  } catch (const std::exception &error) {
    std::cerr << error.what() << std::endl;
  }
  return false;
}

}

extern "C" EMSCRIPTEN_KEEPALIVE int trust_compile(const char *input, int mode) {
  return compile(input, static_cast<trust::BuildMode>(mode));
}
