#include "modules.hpp"

#include "parser.hpp"
#include "prelude.hpp"

#include <fstream>
#include <iterator>
#include <map>

namespace trust {

namespace {

namespace fs = std::filesystem;

class Loader {
public:
  explicit Loader(std::vector<SourceFile> &sources) : sources(sources) {}

  Program run(const fs::path &input) {
    visit(input, true);
    for (size_t index = 0; index < typeOnly.size(); index++) {
      fs::path path = typeOnly[index];
      if (!files.contains(fs::canonical(path))) {
        visit(path, false);
      }
    }
    program.prelude = sources.size();
    sources.push_back({preludePath, preludeSource});
    program.modules.push_back(std::make_unique<Module>(parse(preludeSource, program.prelude)));
    program.order.insert(program.order.begin(), program.prelude);
    for (const std::unique_ptr<Module> &module : program.modules) {
      for (ModuleRequest &request : module->requests) {
        request.file = files.at(fs::canonical(request.path));
      }
    }
    return std::move(program);
  }

private:
  Program program;
  std::vector<SourceFile> &sources;
  std::map<fs::path, size_t> files;
  std::vector<fs::path> typeOnly;

  static SourceFile read(const fs::path &path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
      throw std::runtime_error("cannot read " + path.string());
    }
    return {path.string(), std::string(std::istreambuf_iterator<char>(stream), {})};
  }

  void visit(const fs::path &path, bool isEvaluated) {
    size_t file = sources.size();
    sources.push_back(read(path));
    files[fs::canonical(path)] = file;
    program.modules.push_back(nullptr);
    program.modules[file] = std::make_unique<Module>(parse(sources[file].text, file));
    Module &module = *program.modules[file];
    module.isEvaluated = isEvaluated;
    for (ModuleRequest &request : module.requests) {
      request.path = resolve(path, request);
      if (request.isTypeOnly) {
        typeOnly.push_back(request.path);
      } else if (!files.contains(fs::canonical(request.path))) {
        visit(request.path, isEvaluated);
      }
    }
    program.order.push_back(file);
  }

  static fs::path resolve(const fs::path &importer, const ModuleRequest &request) {
    const std::string &name = request.specifier;
    if (!name.starts_with("./") && !name.starts_with("../")) {
      throw CompileError(request.span, "packages are not supported yet, import a file such as './" + name + "'");
    }
    fs::path base = (importer.parent_path() / name).lexically_normal();
    std::vector<fs::path> candidates = {base};
    if (base.extension() != ".ts") {
      candidates = {base.string() + ".ts", base / "index.ts"};
    }
    for (const fs::path &candidate : candidates) {
      std::error_code ignored;
      if (fs::is_regular_file(candidate, ignored)) {
        return candidate;
      }
    }
    throw CompileError(request.span, "cannot find the file '" + name + "'");
  }
};

}

Program load(const fs::path &input, std::vector<SourceFile> &sources) {
  return Loader(sources).run(input);
}

}
