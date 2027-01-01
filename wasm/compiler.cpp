#include "../src/checker.hpp"
#include "../src/codegen.hpp"
#include "../src/modules.hpp"

#include <emscripten/emscripten.h>

#include <iostream>

namespace {

bool compile(const char *input, mero::BuildMode mode) {
  std::vector<mero::SourceFile> sources;
  try {
    mero::Program program = mero::load(input, sources, true);
    if (!program.errors.empty() || !mero::check(program, sources)) {
      for (const mero::CompileError &error : program.errors) {
        std::cerr << mero::formatError(sources[error.span.file], error);
      }
      std::cerr << std::flush;
      return false;
    }
    mero::CodegenOptions options;
    options.mode = mode;
    options.sources = sources;
    options.objectPath = "/tmp/program.wasm";
    mero::generateObject(program, options);
    return true;
  } catch (const mero::CompileError &error) {
    std::cerr << mero::formatError(sources[error.span.file], error) << std::flush;
  } catch (const std::exception &error) {
    std::cerr << error.what() << std::endl;
  }
  return false;
}

}

extern "C" EMSCRIPTEN_KEEPALIVE int mero_compile(const char *input, int mode) {
  return compile(input, static_cast<mero::BuildMode>(mode));
}
