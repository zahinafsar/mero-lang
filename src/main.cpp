#include "checker.hpp"
#include "codegen.hpp"
#include "format.hpp"
#include "linker.hpp"
#include "modules.hpp"
#include "process.hpp"
#include "server.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <set>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/InitLLVM.h>

namespace {

namespace fs = std::filesystem;

const char *usage = "Usage: trust run <file.tr> [options] [-- <program arguments>]\n"
                    "       trust build <file.tr> [options]\n"
                    "       trust check [files or folders]\n"
                    "       trust test [files or folders] [--filter <text>]\n"
                    "       trust fmt [files or folders] [--check]\n"
                    "       trust lsp\n"
                    "       trust --version\n"
                    "\n"
                    "Options for run and build:\n"
                    "  -o <path>        where to write the program, only for build\n"
                    "  --release        optimize for speed\n"
                    "  --release-fast   optimize for speed and drop array bounds checks\n"
                    "  --profile        optimize for speed and keep line numbers for a profiler\n"
                    "  --native         tune for this exact CPU\n"
                    "  --target <name>  build for another platform\n"
                    "  --library <kind> build a C library, static or shared, with a header file\n"
                    "  --library-path <folder>  also look for C libraries here\n"
                    "  --link <file>    add a C object file or library\n"
                    "\n"
                    "check, test and fmt use the current folder when no file is given.\n";

struct Arguments {
  fs::path input;
  trust::BuildMode mode = trust::BuildMode::Debug;
  bool keepsLines = false;
  bool tuneForHost = false;
  bool runs = false;
  trust::LinkOptions link;
  std::vector<std::string> passed;
};

class TemporaryFile {
public:
  TemporaryFile() {
    llvm::SmallString<128> created;
    if (std::error_code error = llvm::sys::fs::createTemporaryFile("trust", "o", created)) {
      throw std::runtime_error("cannot create a temporary file: " + error.message());
    }
    path = created.str().str();
  }

  ~TemporaryFile() {
    std::error_code ignored;
    fs::remove(path, ignored);
  }

  TemporaryFile(const TemporaryFile &) = delete;
  TemporaryFile &operator=(const TemporaryFile &) = delete;

  std::string path;
};

class TemporaryFolder {
public:
  TemporaryFolder() {
    llvm::SmallString<128> created;
    if (std::error_code error = llvm::sys::fs::createUniqueDirectory("trust", created)) {
      throw std::runtime_error("cannot create a temporary folder: " + error.message());
    }
    path = created.str().str();
  }

  ~TemporaryFolder() {
    std::error_code ignored;
    fs::remove_all(path, ignored);
  }

  TemporaryFolder(const TemporaryFolder &) = delete;
  TemporaryFolder &operator=(const TemporaryFolder &) = delete;

  fs::path path;
};

bool runsHere(const trust::Target &target) {
  const trust::Target &host = trust::hostTarget();
  if (target.system != host.system) {
    return false;
  }
  return target.isArm == host.isArm || (host.system == trust::System::MacOS && host.isArm);
}

Arguments parseArguments(int count, char **values) {
  Arguments arguments;
  std::string command = values[1];
  if (command == "run") {
    arguments.runs = true;
  } else if (command != "build") {
    throw std::runtime_error(usage);
  }
  for (int index = 2; index < count; index++) {
    std::string value = values[index];
    if (value == "--" && arguments.runs) {
      arguments.passed.assign(values + index + 1, values + count);
      break;
    }
    if (value == "-o" && arguments.runs) {
      throw std::runtime_error("-o only works with trust build");
    }
    if (value == "-o") {
      index++;
      if (index >= count) {
        throw std::runtime_error("-o needs a path");
      }
      arguments.link.output = values[index];
    } else if (value == "--target") {
      index++;
      if (index >= count) {
        throw std::runtime_error("--target needs a name, one of " + trust::targetNames());
      }
      arguments.link.target = trust::findTarget(values[index]);
      arguments.link.isTargetChosen = true;
    } else if (value == "--library") {
      index++;
      std::string kind;
      if (index < count) {
        kind = values[index];
      }
      if (arguments.runs) {
        throw std::runtime_error("--library only works with trust build");
      }
      if (kind == "static") {
        arguments.link.kind = trust::OutputKind::StaticLibrary;
      } else if (kind == "shared") {
        arguments.link.kind = trust::OutputKind::SharedLibrary;
      } else {
        throw std::runtime_error("--library needs a kind, static or shared");
      }
    } else if (value == "--library-path" || value == "--link") {
      index++;
      if (index >= count) {
        throw std::runtime_error(value + " needs a path");
      }
      if (!fs::exists(values[index])) {
        throw std::runtime_error("cannot find " + std::string(values[index]));
      }
      if (value == "--link") {
        arguments.link.objects.push_back(fs::absolute(values[index]).string());
      } else {
        arguments.link.folders.push_back(fs::absolute(values[index]).string());
      }
    } else if (value == "--release") {
      arguments.mode = trust::BuildMode::Release;
    } else if (value == "--profile") {
      arguments.mode = trust::BuildMode::Release;
      arguments.keepsLines = true;
    } else if (value == "--release-fast") {
      arguments.mode = trust::BuildMode::ReleaseFast;
    } else if (value == "--native") {
      arguments.tuneForHost = true;
    } else if (value.starts_with("-")) {
      throw std::runtime_error("unknown option " + value + "\n\n" + usage);
    } else if (arguments.input.empty()) {
      arguments.input = value;
    } else {
      throw std::runtime_error("only one input file is supported");
    }
  }
  if (arguments.input.empty()) {
    throw std::runtime_error(usage);
  }
  if (!trust::isSourceFile(arguments.input)) {
    throw std::runtime_error("the input must be a .tr file");
  }
  const trust::Target &target = arguments.link.target;
  if (arguments.tuneForHost && (target.system != trust::hostTarget().system || target.isArm != trust::hostTarget().isArm)) {
    throw std::runtime_error("--native only works when building for this computer");
  }
  if (arguments.runs) {
    if (!runsHere(target)) {
      throw std::runtime_error("programs for " + target.name + " do not run on this computer, use trust build");
    }
    return arguments;
  }
  if (arguments.link.output.empty()) {
    arguments.link.output = trust::outputName(arguments.input.stem().string(), arguments.link.kind, arguments.link.target);
  }
  std::error_code ignored;
  if (fs::equivalent(arguments.input, arguments.link.output, ignored)) {
    throw std::runtime_error("the output would overwrite the input file");
  }
  return arguments;
}

struct ToolArguments {
  std::vector<fs::path> files;
  std::string filter;
  bool onlyChecks = false;
};

ToolArguments parseToolArguments(const std::string &command, int count, char **values) {
  ToolArguments arguments;
  std::vector<std::string> paths;
  for (int index = 2; index < count; index++) {
    std::string value = values[index];
    if (value == "--filter" && command == "test") {
      index++;
      if (index >= count) {
        throw std::runtime_error("--filter needs a text");
      }
      arguments.filter = values[index];
    } else if (value == "--check" && command == "fmt") {
      arguments.onlyChecks = true;
    } else if (value.starts_with("-")) {
      throw std::runtime_error("unknown option " + value + "\n\n" + usage);
    } else {
      paths.push_back(value);
    }
  }
  arguments.files = trust::findSources(paths);
  return arguments;
}

std::string showProblems(const std::vector<trust::CompileError> &problems,
                         const std::vector<trust::SourceFile> &sources) {
  std::string shown;
  for (const trust::CompileError &problem : problems) {
    shown += trust::formatError(sources[problem.span.file], problem);
  }
  return shown;
}

int checkFiles(const std::vector<fs::path> &files) {
  std::set<std::string> shown;
  bool isCorrect = true;
  auto show = [&](const trust::CompileError &problem, const std::vector<trust::SourceFile> &sources) {
    std::string text = showProblems({problem}, sources);
    if (shown.insert(text).second) {
      std::cerr << text;
    }
  };
  for (const fs::path &file : files) {
    trust::resetTypes();
    std::vector<trust::SourceFile> sources;
    trust::Program program = trust::load(file, sources, false);
    program.findsWarnings = true;
    if (program.errors.empty()) {
      trust::check(program, sources);
    }
    for (const trust::CompileError &problem : program.errors) {
      isCorrect = false;
      show(problem, sources);
    }
    for (const trust::CompileError &problem : program.warnings) {
      show(problem, sources);
    }
  }
  if (!isCorrect) {
    return 1;
  }
  return 0;
}

bool build(const Arguments &arguments);

std::string readText(const fs::path &path) {
  std::ifstream file(path, std::ios::binary);
  if (!file) {
    throw std::runtime_error("cannot read " + path.generic_string());
  }
  return {std::istreambuf_iterator<char>(file), {}};
}

int formatFiles(const ToolArguments &given) {
  bool isCorrect = true;
  for (const fs::path &path : given.files) {
    std::string text = readText(path);
    try {
      std::string formatted = trust::formatSource(text, 0);
      if (formatted == text) {
        continue;
      }
      std::cout << path.generic_string() << "\n";
      if (given.onlyChecks) {
        isCorrect = false;
        continue;
      }
      std::ofstream file(path, std::ios::binary);
      file << formatted;
      file.close();
      if (!file) {
        throw std::runtime_error("cannot write " + path.generic_string());
      }
    } catch (const trust::CompileError &error) {
      isCorrect = false;
      std::cerr << trust::formatError({path.generic_string(), text}, error);
    } catch (const std::exception &error) {
      isCorrect = false;
      std::cerr << path.generic_string() << ": " << error.what() << "\n";
    }
  }
  if (!isCorrect) {
    return 1;
  }
  return 0;
}

bool isTestFile(const fs::path &path) {
  return path.stem().extension() == ".test";
}

int testFiles(const ToolArguments &given) {
  size_t files = 0;
  size_t failed = 0;
  for (const fs::path &file : given.files) {
    if (!isTestFile(file)) {
      continue;
    }
    files++;
    std::cout << file.generic_string() << std::endl;
    TemporaryFolder folder;
    Arguments arguments;
    arguments.input = file;
    arguments.runs = true;
    arguments.link.output =
        folder.path / trust::outputName("program", trust::OutputKind::Program, arguments.link.target);
    std::vector<std::string> command = {arguments.link.output.string()};
    if (!given.filter.empty()) {
      command.insert(command.end(), {"--filter", given.filter});
    }
    trust::resetTypes();
    if (!build(arguments) || trust::runCommand(command) != 0) {
      failed++;
    }
  }
  if (files == 0) {
    throw std::runtime_error("there are no test files, their names end in .test.tr");
  }
  std::cout << "\n" << files - failed << " of " << files << " test files passed\n";
  if (failed > 0) {
    return 1;
  }
  return 0;
}

bool build(const Arguments &arguments) {
  std::vector<trust::SourceFile> sources;
  bool isWeb = arguments.link.target.system == trust::System::Web;
  trust::Program program = trust::load(arguments.input, sources, isWeb);
  if (arguments.link.target.system == trust::System::Windows || isWeb) {
    program.longType = trust::Type::Number32;
  }
  if (isWeb) {
    program.sizeType = trust::Type::Unumber32;
  }
  program.isLibraryBuild = arguments.link.kind != trust::OutputKind::Program;
  program.findsWarnings = !arguments.runs;
  if (!program.errors.empty() || !trust::check(program, sources)) {
    std::cerr << showProblems(program.errors, sources);
    return false;
  }
  std::cerr << showProblems(program.warnings, sources);
  trust::LinkOptions link = arguments.link;
  bool usesLibraries = std::any_of(program.libraries.begin(), program.libraries.end(), [](const std::string &name) {
    return name != "c" && name != "m" && name != "pthread";
  });
  bool needsGlibc = program.isLibraryBuild || usesLibraries || !link.objects.empty();
  if (!link.isTargetChosen && link.target.system == trust::System::Linux && needsGlibc) {
    link.target = trust::findTarget(link.target.name + "-gnu");
  }

  bool isDebug = arguments.mode == trust::BuildMode::Debug;
  link.keepsDebugInfo = (isDebug || arguments.keepsLines) && !arguments.runs;
  TemporaryFile object;
  trust::CodegenOptions options;
  options.mode = arguments.mode;
  options.tuneForHost = arguments.tuneForHost;
  options.keepsLines = arguments.keepsLines;
  options.sources = sources;
  options.objectPath = object.path;
  options.target = link.target;
  try {
    trust::generateObject(program, options);
  } catch (const trust::CompileError &error) {
    std::cerr << showProblems({error}, sources);
    return false;
  }
  trust::link(object.path, link, program);
  return true;
}

}

int main(int count, char **values) {
  llvm::InitLLVM setup(count, values);
#ifdef _WIN32
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
  _setmode(_fileno(stderr), _O_BINARY);
#endif
  if (count == 2 && std::string(values[1]) == "--version") {
    std::cout << "trust " << TRUST_VERSION << "\n";
    return 0;
  }
  try {
    if (count < 2) {
      throw std::runtime_error(usage);
    }
    std::string command = values[1];
    if (command == "check") {
      return checkFiles(parseToolArguments(command, count, values).files);
    }
    if (command == "lsp") {
      return trust::serveEditor();
    }
    if (command == "fmt") {
      return formatFiles(parseToolArguments(command, count, values));
    }
    if (command == "test") {
      return testFiles(parseToolArguments(command, count, values));
    }
    Arguments arguments = parseArguments(count, values);
    std::optional<TemporaryFolder> folder;
    if (arguments.runs) {
      folder.emplace();
      arguments.link.output =
          folder->path / trust::outputName("program", trust::OutputKind::Program, arguments.link.target);
    }
    if (!build(arguments)) {
      return 1;
    }
    if (arguments.runs) {
      std::vector<std::string> started = arguments.passed;
      started.insert(started.begin(), arguments.link.output.string());
      return trust::runCommand(started);
    }
  } catch (const std::exception &error) {
    std::cerr << error.what() << "\n";
    return 1;
  }
  return 0;
}
