#include "modules.hpp"

#include "library.hpp"
#include "parser.hpp"
#include "prelude.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace mero {

namespace {

namespace fs = std::filesystem;

struct LibraryGlobal {
  const char *name;
  const char *file;
};

const LibraryGlobal libraryGlobals[] = {
    {"Math", "math"},     {"JSON", "json"},           {"JsonValue", "json"},
    {"JsonError", "json"},
    {"Date", "date"},     {"RegExp", "regexp"},       {"RegExpMatch", "regexp"},
    {"Promise", "promise"},         {"async", "promise"},           {"await", "promise"},
    {"detach", "promise"},          {"setTimeout", "promise"},      {"clearTimeout", "promise"},
    {"setInterval", "promise"},     {"clearInterval", "promise"},
    {"fetch", "http"},              {"Headers", "http"},            {"AbortController", "http"},
    {"FetchOptions", "http"},       {"FetchResponse", "http"},
    {"performance", "performance"},
    {"URL", "url"},                 {"URLSearchParams", "url"},     {"encodeURIComponent", "url"},
    {"encodeURI", "url"},           {"decodeURIComponent", "url"},  {"decodeURI", "url"},
    {"btoa", "url"},                {"atob", "url"},                {"TextEncoder", "url"},
    {"TextDecoder", "url"},
    {"AbortSignal", "http"},        {"queueMicrotask", "promise"},  {"PromiseSettledResult", "promise"}, {"AggregateError", "promise"},
    {"%text", "text"},              {"%array", "array"},            {"%object", "object"},            {"parseInt", "text"},           {"parseFloat", "text"},         {"isNaN", "text"},
    {"isFinite", "text"},
};

const std::set<std::string> hiddenLibraries = {"math", "json", "date", "regexp", "system", "promise", "text", "array", "object", "url", "performance"};


const std::set<std::string> textNames = {"charAt", "at", "codePointAt", "substring", "substr", "trimStart", "trimEnd", "lastIndexOf",
    "repeat", "padStart", "padEnd", "toUpperCase", "toLowerCase", "concat", "normalize", "toLocaleUpperCase", "toLocaleLowerCase",
    "localeCompare", "isWellFormed", "toWellFormed", "includes", "startsWith", "endsWith", "split", "toFixed", "toPrecision",
    "toExponential", "toString", "fromCharCode", "fromCodePoint", "isInteger", "isSafeInteger"};

const std::set<std::string> arrayNames = {"at", "includes", "indexOf", "lastIndexOf", "slice", "toReversed", "with", "find", "findLast",
    "findLastIndex", "reduce", "reduceRight", "reverse", "fill", "copyWithin", "shift", "pop", "unshift", "splice", "push",
    "toSpliced", "concat", "toSorted", "flat", "flatMap", "join", "entries", "values", "keys", "sort", "from"};

bool mentions(const std::string &text, const std::string &name) {
  auto isPart = [](char character) {
    return std::isalnum(static_cast<unsigned char>(character)) || character == '_' || character == '$';
  };
  for (size_t start = text.find(name); start != std::string::npos; start = text.find(name, start + 1)) {
    size_t end = start + name.size();
    if ((start == 0 || !isPart(text[start - 1])) && (end == text.size() || !isPart(text[end]))) {
      return true;
    }
  }
  return false;
}

bool mentionsAny(const std::string &text, const std::set<std::string> &names) {
  size_t start = 0;
  while (start < text.size()) {
    size_t end = start;
    while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '_')) {
      end++;
    }
    if (end > start && names.contains(text.substr(start, end - start))) {
      return true;
    }
    start = end + 1;
  }
  return false;
}

class Loader {
public:
  Loader(std::vector<SourceFile> &sources, bool isWeb, const Overlay &overlay)
      : sources(sources), isWeb(isWeb), overlay(overlay) {}

  Program run(const fs::path &input) {
    visit(input, true);
    for (size_t index = 0; index < typeOnly.size(); index++) {
      fs::path path = typeOnly[index];
      if (!files.contains(keyOf(path))) {
        visit(path, false);
      }
    }
    if (!program.errors.empty()) {
      return std::move(program);
    }
    loadGlobals();
    program.prelude = sources.size();
    sources.push_back({preludePath, preludeSource});
    program.modules.push_back(std::make_unique<Module>(parse(preludeSource, program.prelude)));
    program.modules.back()->isLibrary = true;
    program.order.insert(program.order.begin(), program.prelude);
    for (const std::unique_ptr<Module> &module : program.modules) {
      for (ModuleRequest &request : module->requests) {
        request.file = files.at(keyOf(request.path));
      }
    }
    return std::move(program);
  }

private:
  Program program;
  std::vector<SourceFile> &sources;
  bool isWeb;
  const Overlay &overlay;
  std::map<fs::path, size_t> files;
  std::vector<fs::path> typeOnly;

  struct ForeignSource {
    std::string name;
    fs::path file;
  };

  std::map<fs::path, ForeignSource> foreignSources;

  static bool isLibrary(const fs::path &path) {
    return path.generic_string().starts_with("<mero:");
  }

  static bool isForeign(const fs::path &path) {
    return path.generic_string().starts_with("<c:");
  }

  static fs::path keyOf(const fs::path &path) {
    if (isLibrary(path) || isForeign(path)) {
      return path;
    }
    return fs::weakly_canonical(path);
  }

  static bool declares(const std::string &text, const std::string &name) {
    return text.find("function " + name) != std::string::npos || text.find("class " + name) != std::string::npos ||
           text.find("interface " + name) != std::string::npos || text.find("type " + name) != std::string::npos;
  }

  bool usesGlobal(const LibraryGlobal &global) const {
    if (std::string(global.name) == "%object") {
      return true;
    }
    for (size_t file = 0; file < program.modules.size(); file++) {
      const Module &module = *program.modules[file];
      bool needsPattern = (module.hasPattern || mentions(sources[file].text, "replaceAll")) &&
                          std::string(global.file) == "regexp";
      bool isChecked = !module.isLibrary || sources[file].path == "<mero:test>";
      const std::set<std::string> *names = nullptr;
      if (std::string(global.name) == "%text") {
        names = &textNames;
      } else if (std::string(global.name) == "%array") {
        names = &arrayNames;
      }
      bool usesMethod = names != nullptr && mentionsAny(sources[file].text, *names);
      if (names == &arrayNames) {
        usesMethod = usesMethod || sources[file].text.find(".length =") != std::string::npos;
      }
      if (isChecked && std::string(global.name) == "JSON" && mentions(sources[file].text, "json") &&
          mentions(sources[file].text, "fetch")) {
        return true;
      }
      if (std::string(global.file) == "http") {
        if (isChecked && mentions(sources[file].text, global.name) && !declares(sources[file].text, global.name)) {
          return true;
        }
        continue;
      }
      if (isChecked && (needsPattern || usesMethod || mentions(sources[file].text, global.name))) {
        return true;
      }
    }
    return false;
  }

  void loadGlobals() {
    for (const LibraryGlobal &global : libraryGlobals) {
      std::optional<LibraryFile> library = findLibrary(global.file);
      bool isLoaded = library && std::string(global.file) == "promise" && files.contains(library->path);
      if (!library || (!isLoaded && !usesGlobal(global))) {
        continue;
      }
      if (!files.contains(library->path)) {
        visit(library->path, true);
      }
      for (const LibraryGlobal &other : libraryGlobals) {
        if (std::string(other.file) == global.file) {
          program.globals[other.name] = files.at(library->path);
        }
      }
    }
    std::stable_partition(program.order.begin(), program.order.end(),
                          [this](size_t file) { return program.modules[file]->isLibrary; });
  }

  SourceFile read(const fs::path &path) {
    if (isLibrary(path)) {
      std::string name = path.generic_string();
      return {name, findLibrary(name.substr(6, name.size() - 7))->text};
    }
    if (!overlay.empty()) {
      std::error_code ignored;
      auto entry = overlay.find(fs::weakly_canonical(path, ignored));
      if (entry != overlay.end()) {
        return {path.generic_string(), entry->second};
      }
    }
    std::ifstream stream(path, std::ios::binary);
    if (!stream) {
      throw std::runtime_error("cannot read " + path.generic_string());
    }
    return {path.generic_string(), std::string(std::istreambuf_iterator<char>(stream), {})};
  }

  void visit(const fs::path &path, bool isEvaluated) {
    size_t file = sources.size();
    if (isForeign(path)) {
      const ForeignSource &source = foreignSources.at(path);
      sources.push_back(read(source.file));
      if (isEvaluated) {
        program.libraries.insert(source.name.substr(2));
      }
    } else {
      sources.push_back(read(path));
    }
    files[keyOf(path)] = file;
    program.modules.push_back(nullptr);
    try {
      if (isForeign(path)) {
        program.modules[file] =
            std::make_unique<Module>(parseForeign(sources[file].text, file, foreignSources.at(path).name));
      } else {
        program.modules[file] = std::make_unique<Module>(parse(sources[file].text, file));
      }
    } catch (const CompileError &error) {
      program.errors.push_back(error);
      program.modules[file] = std::make_unique<Module>();
    }
    program.usesThreads = program.usesThreads || path == "<mero:thread>";
    program.usesSecurity = program.usesSecurity || path == "<mero:tls>" || path == "<mero:crypto>";
    Module &module = *program.modules[file];
    module.isEvaluated = isEvaluated || isLibrary(path);
    module.isLibrary = isLibrary(path);
    module.isForeign = isForeign(path);
    for (ModuleRequest &request : module.requests) {
      try {
        if (request.specifier.starts_with("c:")) {
          request.path = resolveForeign(path, module, request);
        } else {
          request.path = resolve(path, request);
        }
      } catch (const CompileError &error) {
        program.errors.push_back(error);
        continue;
      }
      if (request.isTypeOnly) {
        typeOnly.push_back(request.path);
      } else if (!files.contains(keyOf(request.path))) {
        visit(request.path, isEvaluated);
      }
    }
    program.order.push_back(file);
  }

  fs::path resolveForeign(const fs::path &importer, const Module &module, const ModuleRequest &request) {
#ifdef __EMSCRIPTEN__
    throw CompileError(request.span, "C libraries do not work in the browser");
#endif
    const std::string &name = request.specifier;
    fs::path home = importer;
    if (isForeign(importer)) {
      home = foreignSources.at(importer).file;
    }
    std::optional<fs::path> found;
    if (module.foreignModules.contains(name) || (isForeign(importer) && declaresForeign(home, name))) {
      found = home;
    }
    std::error_code ignored;
    fs::path folder = fs::absolute(home).lexically_normal().parent_path();
    while (!found) {
      fs::path candidate = folder / (name.substr(2) + ".d.ts");
      if (fs::is_regular_file(candidate, ignored) && declaresForeign(candidate, name)) {
        found = candidate.lexically_proximate(fs::current_path());
      }
      if (folder == folder.parent_path()) {
        break;
      }
      folder = folder.parent_path();
    }
    if (!found) {
      throw CompileError(request.span, "cannot find the declarations of '" + name + "', write them in " +
                                           name.substr(2) + ".d.ts as declare module \"" + name + "\" { ... }");
    }
    fs::path key = "<" + name + ">" + fs::canonical(*found).generic_string();
    foreignSources[key] = {name, *found};
    return key;
  }

  bool declaresForeign(const fs::path &path, const std::string &name) {
    return parse(read(path).text, 0).foreignModules.contains(name);
  }

  fs::path resolveLibrary(const std::string &name, Span span) const {
    std::optional<LibraryFile> found = findLibrary(name);
    if (isWeb && (name == "net" || name == "tls" || name == "http" || name == "crypto")) {
      throw CompileError(span, "'mero:" + name + "' does not work in WebAssembly");
    }
    if (found && (!hiddenLibraries.contains(name) || isLibrary(sources[span.file].path))) {
      return found->path;
    }
    std::string shown;
    for (const std::string &known : libraryNames()) {
      if (!hiddenLibraries.contains(known)) {
        shown += ", mero:" + known;
      }
    }
    throw CompileError(span, "there is no library 'mero:" + name + "', use one of" + shown.substr(1));
  }

  fs::path resolve(const fs::path &importer, const ModuleRequest &request) const {
    const std::string &name = request.specifier;
    if (name.starts_with("mero:")) {
      return resolveLibrary(name.substr(5), request.span);
    }
    if (!name.starts_with("./") && !name.starts_with("../")) {
      throw CompileError(request.span, "packages are not supported yet, import a file such as './" + name + "'");
    }
    fs::path base = (importer.parent_path() / name).lexically_normal();
    std::vector<fs::path> candidates = {base};
    if (!isSourceFile(base)) {
      candidates = {base.string() + ".mero", base.string() + ".ts", base / "index.mero", base / "index.ts"};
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

bool isLibraryGlobal(const std::string &file, const std::string &name) {
  return std::any_of(std::begin(libraryGlobals), std::end(libraryGlobals), [&](const LibraryGlobal &global) {
    return name == global.name && file == "<mero:" + std::string(global.file) + ">";
  });
}

bool isSourceFile(const fs::path &path) {
  return path.extension() == ".mero" || path.extension() == ".ts";
}

static void addSources(const fs::path &folder, std::set<fs::path> &found) {
  for (const fs::directory_entry &entry : fs::directory_iterator(folder)) {
    const std::string name = entry.path().filename().generic_string();
    if (name.starts_with(".") || name == "node_modules") {
      continue;
    }
    if (entry.is_directory() && !entry.is_symlink()) {
      addSources(entry.path(), found);
    } else if (entry.is_regular_file() && isSourceFile(entry.path()) && !name.ends_with(".d.ts")) {
      found.insert(entry.path().lexically_normal());
    }
  }
}

std::vector<fs::path> findSources(const std::vector<std::string> &paths) {
  std::set<fs::path> found;
  if (paths.empty()) {
    addSources(".", found);
  }
  for (const std::string &path : paths) {
    if (fs::is_directory(path)) {
      addSources(path, found);
    } else if (!fs::exists(path)) {
      throw std::runtime_error("cannot find " + path);
    } else if (!isSourceFile(path)) {
      throw std::runtime_error(path + " is not a .mero file");
    } else {
      found.insert(path);
    }
  }
  return {found.begin(), found.end()};
}

Program load(const fs::path &input, std::vector<SourceFile> &sources, bool isWeb, const Overlay &overlay) {
  return Loader(sources, isWeb, overlay).run(input);
}

}
