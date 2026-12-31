#include "checker.hpp"
#include "codegen.hpp"
#include "linker.hpp"
#include "modules.hpp"
#include "process.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <optional>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/InitLLVM.h>

namespace {

namespace fs = std::filesystem;

const char *usage = "Usage: trust run <file.ts> [options] [-- <program arguments>]\n"
                    "       trust build <file.ts> [options]\n"
                    "       trust --version\n"
                    "\n"
                    "Options:\n"
                    "  -o <path>        where to write the program, only for build\n"
                    "  --release        optimize for speed\n"
                    "  --release-fast   optimize for speed and drop array bounds checks\n"
                    "  --native         tune for this exact CPU\n"
                    "  --target <name>  build for another platform\n"
                    "  --library <kind> build a C library, static or shared, with a header file\n"
                    "  --library-path <folder>  also look for C libraries here\n"
                    "  --link <file>    add a C object file or library\n";

struct Arguments {
  fs::path input;
  trust::BuildMode mode = trust::BuildMode::Debug;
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
  if (count < 2) {
    throw std::runtime_error(usage);
  }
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
  if (arguments.input.extension() != ".ts") {
    throw std::runtime_error("the input must be a .ts file");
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

void build(const Arguments &arguments, std::vector<trust::SourceFile> &sources) {
  bool isWeb = arguments.link.target.system == trust::System::Web;
  trust::Program program = trust::load(arguments.input, sources, isWeb);
  if (arguments.link.target.system == trust::System::Windows || isWeb) {
    program.longType = trust::Type::Number32;
  }
  if (isWeb) {
    program.sizeType = trust::Type::Unumber32;
  }
  program.isLibraryBuild = arguments.link.kind != trust::OutputKind::Program;
  trust::check(program);
  trust::LinkOptions link = arguments.link;
  bool usesLibraries = std::any_of(program.libraries.begin(), program.libraries.end(), [](const std::string &name) {
    return name != "c" && name != "m" && name != "pthread";
  });
  bool needsGlibc = program.isLibraryBuild || usesLibraries || !link.objects.empty();
  if (!link.isTargetChosen && link.target.system == trust::System::Linux && needsGlibc) {
    link.target = trust::findTarget(link.target.name + "-gnu");
  }

  TemporaryFile object;
  trust::CodegenOptions options;
  options.mode = arguments.mode;
  options.tuneForHost = arguments.tuneForHost;
  options.sources = sources;
  options.objectPath = object.path;
  options.target = link.target;
  trust::generateObject(program, options);
  trust::link(object.path, link, program);
}

}

int main(int count, char **values) {
  llvm::InitLLVM setup(count, values);
#ifdef _WIN32
  _setmode(_fileno(stdout), _O_BINARY);
  _setmode(_fileno(stderr), _O_BINARY);
#endif
  if (count == 2 && std::string(values[1]) == "--version") {
    std::cout << "trust " << TRUST_VERSION << "\n";
    return 0;
  }
  try {
    Arguments arguments = parseArguments(count, values);
    std::vector<trust::SourceFile> sources;
    std::optional<TemporaryFolder> folder;
    if (arguments.runs) {
      folder.emplace();
      arguments.link.output =
          folder->path / trust::outputName("program", trust::OutputKind::Program, arguments.link.target);
    }
    try {
      build(arguments, sources);
    } catch (const trust::CompileError &error) {
      std::cerr << trust::formatError(sources[error.span.file], error);
      return 1;
    }
    if (arguments.runs) {
      std::vector<std::string> command = arguments.passed;
      command.insert(command.begin(), arguments.link.output.string());
      return trust::runCommand(command);
    }
  } catch (const std::exception &error) {
    std::cerr << error.what() << "\n";
    return 1;
  }
  return 0;
}
