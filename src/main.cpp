#include "checker.hpp"
#include "codegen.hpp"
#include "modules.hpp"

#include <csignal>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <optional>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <mach-o/dyld.h>

extern char **environ;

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
                    "  --native         tune for this exact CPU\n";

struct Arguments {
  fs::path input;
  fs::path output;
  trust::BuildMode mode = trust::BuildMode::Debug;
  bool tuneForHost = false;
  bool runs = false;
  std::vector<std::string> passed;
};

class TemporaryFile {
public:
  TemporaryFile() {
    std::string pattern = (fs::temp_directory_path() / "trust-XXXXXX.o").string();
    int descriptor = mkstemps(pattern.data(), 2);
    if (descriptor == -1) {
      throw std::runtime_error(std::string("cannot create a temporary file: ") + std::strerror(errno));
    }
    close(descriptor);
    path = pattern;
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
    std::string pattern = (fs::temp_directory_path() / "trust-XXXXXX").string();
    if (mkdtemp(pattern.data()) == nullptr) {
      throw std::runtime_error(std::string("cannot create a temporary folder: ") + std::strerror(errno));
    }
    path = pattern;
  }

  ~TemporaryFolder() {
    std::error_code ignored;
    fs::remove_all(path, ignored);
  }

  TemporaryFolder(const TemporaryFolder &) = delete;
  TemporaryFolder &operator=(const TemporaryFolder &) = delete;

  fs::path path;
};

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
      arguments.output = values[index];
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
  if (arguments.runs) {
    return arguments;
  }
  if (arguments.output.empty()) {
    arguments.output = arguments.input.stem();
  }
  std::error_code ignored;
  if (fs::equivalent(arguments.input, arguments.output, ignored)) {
    throw std::runtime_error("the output would overwrite the input file");
  }
  return arguments;
}

fs::path findRuntime(const std::string &name) {
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string buffer(size, '\0');
  if (_NSGetExecutablePath(buffer.data(), &size) != 0) {
    throw std::runtime_error("cannot find the trust executable");
  }
  fs::path runtime = fs::canonical(buffer.c_str()).parent_path() / name;
  if (!fs::exists(runtime)) {
    throw std::runtime_error("cannot find the trust runtime at " + runtime.string());
  }
  return runtime;
}

void link(const std::string &object, const fs::path &output, bool usesSecurity) {
  std::vector<std::string> command = {
      "/usr/bin/clang++", "-mmacosx-version-min=13.3", "-Wl,-dead_strip", object,
      findRuntime("runtime.o").string(), "-o", fs::absolute(output).string(),
  };
  if (usesSecurity) {
    for (const char *name : {"secure.o", "libssl.a", "libcrypto.a"}) {
      command.push_back(findRuntime(name).string());
    }
    command.push_back("-Wl,-w");
  }
  std::vector<char *> values;
  for (std::string &value : command) {
    values.push_back(value.data());
  }
  values.push_back(nullptr);

  pid_t process = 0;
  int error = posix_spawn(&process, values[0], nullptr, nullptr, values.data(), environ);
  if (error != 0) {
    throw std::runtime_error(std::string("cannot run the linker: ") + std::strerror(error));
  }
  int status = 0;
  while (waitpid(process, &status, 0) == -1) {
    if (errno != EINTR) {
      throw std::runtime_error(std::string("cannot wait for the linker: ") + std::strerror(errno));
    }
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    throw std::runtime_error("linking failed");
  }
}

void build(const Arguments &arguments, std::vector<trust::SourceFile> &sources) {
  trust::Program program = trust::load(arguments.input, sources);
  trust::check(program);

  TemporaryFile object;
  trust::CodegenOptions options;
  options.mode = arguments.mode;
  options.tuneForHost = arguments.tuneForHost;
  options.sources = sources;
  options.objectPath = object.path;
  trust::generateObject(program, options);
  link(object.path, arguments.output, program.usesSecurity);
}

int run(const fs::path &program, std::vector<std::string> passed) {
  passed.insert(passed.begin(), program.string());
  std::vector<char *> values;
  for (std::string &value : passed) {
    values.push_back(value.data());
  }
  values.push_back(nullptr);
  sigset_t defaults;
  sigemptyset(&defaults);
  sigaddset(&defaults, SIGINT);
  sigaddset(&defaults, SIGQUIT);
  posix_spawnattr_t attributes;
  posix_spawnattr_init(&attributes);
  posix_spawnattr_setsigdefault(&attributes, &defaults);
  posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF);
  std::signal(SIGINT, SIG_IGN);
  std::signal(SIGQUIT, SIG_IGN);

  pid_t process = 0;
  int error = posix_spawn(&process, values[0], nullptr, &attributes, values.data(), environ);
  posix_spawnattr_destroy(&attributes);
  if (error != 0) {
    throw std::runtime_error(std::string("cannot run the program: ") + std::strerror(error));
  }
  int status = 0;
  while (waitpid(process, &status, 0) == -1) {
    if (errno != EINTR) {
      throw std::runtime_error(std::string("cannot wait for the program: ") + std::strerror(errno));
    }
  }
  if (WIFSIGNALED(status)) {
    return 128 + WTERMSIG(status);
  }
  return WEXITSTATUS(status);
}

}

int main(int count, char **values) {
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
      arguments.output = folder->path / "program";
    }
    try {
      build(arguments, sources);
    } catch (const trust::CompileError &error) {
      std::cerr << trust::formatError(sources[error.span.file], error);
      return 1;
    }
    if (arguments.runs) {
      return run(arguments.output, arguments.passed);
    }
  } catch (const std::exception &error) {
    std::cerr << error.what() << "\n";
    return 1;
  }
  return 0;
}
