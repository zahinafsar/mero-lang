#include "linker.hpp"

#include "header.hpp"
#include "process.hpp"

#include <algorithm>
#include <fstream>
#include <stdexcept>

#include <lld/Common/Driver.h>
#include <llvm/Object/Archive.h>
#include <llvm/Object/ArchiveWriter.h>
#include <llvm/Support/raw_ostream.h>

LLD_HAS_DRIVER(elf)
LLD_HAS_DRIVER(macho)
LLD_HAS_DRIVER(mingw)
LLD_HAS_DRIVER(wasm)

namespace trust {

namespace fs = std::filesystem;

namespace {

fs::path platformFile(const Target &target, const std::string &name) {
  fs::path folder = executablePath().parent_path() / "platforms" / target.name;
  if (!fs::exists(folder)) {
    throw std::runtime_error("this copy of trust has no files for " + target.name + ", expected them at " +
                             folder.string());
  }
  return folder / name;
}

fs::path runtimeFile(const std::string &name) {
  fs::path path = executablePath().parent_path() / name;
  if (!fs::exists(path)) {
    throw std::runtime_error("cannot find the trust runtime at " + path.string());
  }
  return path;
}

bool hasOwnRuntime(const Target &target) {
  return target.name == hostTarget().name && fs::exists(executablePath().parent_path() / "runtime.o");
}

std::vector<std::string> supportFiles(const Target &target) {
  std::ifstream list(platformFile(target, "order.txt"));
  std::vector<std::string> result;
  std::string name;
  while (std::getline(list, name)) {
    result.push_back(platformFile(target, name).string());
  }
  return result;
}

bool isStartFile(const std::string &path) {
  return fs::path(path).filename().string().find("crt1.") != std::string::npos;
}

std::vector<std::string> runtimeArchives(const Target &target, const Program &program) {
  std::vector<std::string> result = {platformFile(target, "libtrust.a").string()};
  if (program.usesSecurity) {
    for (const char *name : {"libsecure.a", "libssl.a", "libcrypto.a"}) {
      result.push_back(platformFile(target, name).string());
    }
  }
  return result;
}

void addLibraries(std::vector<std::string> &command, const LinkOptions &options, const Program &program) {
  command.insert(command.end(), options.objects.begin(), options.objects.end());
  for (const std::string &folder : options.folders) {
    command.push_back("-L" + folder);
  }
  for (const std::string &name : program.libraries) {
    if (name != "c") {
      command.push_back("-l" + name);
    }
  }
}

void runBuiltIn(const std::vector<std::string> &command) {
  std::vector<const char *> values;
  for (const std::string &value : command) {
    values.push_back(value.c_str());
  }
  const lld::DriverDef drivers[] = {
      {lld::Gnu, &lld::elf::link}, {lld::MinGW, &lld::mingw::link}, {lld::Darwin, &lld::macho::link},
      {lld::Wasm, &lld::wasm::link}};
  lld::Result result = lld::lldMain(values, llvm::outs(), llvm::errs(), drivers);
  if (result.retCode != 0) {
    throw std::runtime_error("linking failed");
  }
}

std::vector<std::string> systemFolders(const Target &target) {
  std::string machine = "x86_64-linux-gnu";
  if (target.isArm) {
    machine = "aarch64-linux-gnu";
  }
  return {"/usr/local/lib", "/usr/lib/" + machine, "/lib/" + machine, "/usr/lib64", "/usr/lib"};
}

void linkForLinux(const std::string &object, const LinkOptions &options, const Program &program) {
  const Target &target = options.target;
  std::string emulation = "elf_x86_64";
  std::string loader = "/lib64/ld-linux-x86-64.so.2";
  if (target.isArm) {
    emulation = "aarch64linux";
    loader = "/lib/ld-linux-aarch64.so.1";
  }
  std::vector<std::string> command = {"ld.lld", "-m", emulation, "-o", fs::absolute(options.output).string(),
                                      "--gc-sections", "--eh-frame-hdr", "--build-id=none", "-O2",
                                      "-z", "noexecstack", "-z", "relro", "-z", "now", "-z", "stack-size=8388608"};
  if (options.kind == OutputKind::SharedLibrary) {
    if (!target.usesGlibc) {
      throw std::runtime_error("a shared library cannot be static, use --target " + target.name + "-gnu");
    }
    command.push_back("-shared");
    command.push_back("--exclude-libs=ALL");
    command.push_back("-soname=" + options.output.filename().string());
  } else if (target.usesGlibc) {
    command.insert(command.end(), {"-pie", "-dynamic-linker", loader, "--allow-shlib-undefined"});
  } else {
    command.insert(command.end(), {"-static", "-no-pie"});
  }
  std::vector<std::string> support = supportFiles(target);
  for (const std::string &path : support) {
    if (isStartFile(path) && options.kind == OutputKind::Program) {
      command.push_back(path);
    }
  }
  command.push_back(object);
  addLibraries(command, options, program);
  if (target.usesGlibc && hostTarget().system == System::Linux && hostTarget().isArm == target.isArm) {
    for (const std::string &folder : systemFolders(target)) {
      command.push_back("-L" + folder);
    }
  }
  command.push_back("--start-group");
  for (const std::string &path : runtimeArchives(target, program)) {
    command.push_back(path);
  }
  command.push_back("--as-needed");
  for (const std::string &path : support) {
    if (!isStartFile(path)) {
      command.push_back(path);
    }
  }
  command.push_back("--end-group");
  runBuiltIn(command);
}

void linkForWindows(const std::string &object, const LinkOptions &options, const Program &program) {
  const Target &target = options.target;
  std::vector<std::string> command = {"ld.lld", "-m", "i386pep", "-o", fs::absolute(options.output).string(),
                                      "--gc-sections", "-Bstatic", "--stack", "8388608", "-s",
                                      "-Xlink=-alternatename:__image_base__=__ImageBase"};
  std::string startName = "crt2.obj";
  if (options.kind == OutputKind::SharedLibrary) {
    startName = "dllcrt2.obj";
    fs::path imports = options.output;
    command.push_back("-shared");
    command.push_back("--out-implib=" + fs::absolute(imports.replace_extension(".lib")).string());
    for (const auto &[name, function] : program.foreignExports) {
      command.push_back("-Xlink=-export:" + name);
    }
  }
  command.push_back(platformFile(target, startName).string());
  command.push_back(object);
  addLibraries(command, options, program);
  command.push_back("--start-group");
  for (const std::string &path : runtimeArchives(target, program)) {
    command.push_back(path);
  }
  for (const std::string &path : supportFiles(target)) {
    if (fs::path(path).filename() != "crt2.obj") {
      command.push_back(path);
    }
  }
  command.push_back("--end-group");
  runBuiltIn(command);
}

void linkForWeb(const std::string &object, const LinkOptions &options, const Program &program) {
  const Target &target = options.target;
  if (program.usesSecurity) {
    throw std::runtime_error("trust:crypto and secure connections do not work in WebAssembly");
  }
  std::vector<std::string> command = {"wasm-ld", "-o", fs::absolute(options.output).string(), "--gc-sections",
                                      "--stack-first", "--fatal-warnings", "-z", "stack-size=8388608", "-s"};
  std::string startName = "crt1-command.o";
  if (options.kind == OutputKind::SharedLibrary) {
    startName = "crt1-reactor.o";
    command.insert(command.end(), {"--entry", "_initialize"});
    for (const auto &[name, function] : program.foreignExports) {
      command.push_back("--export=" + name);
    }
  }
  command.push_back(platformFile(target, startName).string());
  command.push_back(object);
  addLibraries(command, options, program);
  for (const std::string &path : runtimeArchives(target, program)) {
    command.push_back(path);
  }
  for (const std::string &path : supportFiles(target)) {
    if (!fs::path(path).filename().string().starts_with("crt1")) {
      command.push_back(path);
    }
  }
  runBuiltIn(command);
}

bool hasAppleTools() {
#ifdef __APPLE__
  return fs::exists("/Library/Developer/CommandLineTools") || fs::exists("/var/db/xcode_select_link") ||
         fs::exists("/Applications/Xcode.app");
#else
  return false;
#endif
}

void keepDebugInfo(const fs::path &output) {
  for (const char *folder : {"/Library/Developer/CommandLineTools/usr/bin", "/var/db/xcode_select_link/usr/bin",
                             "/Applications/Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/bin"}) {
    fs::path tool = fs::path(folder) / "dsymutil";
    if (fs::exists(tool)) {
      runCommand({tool.string(), fs::absolute(output).string()});
      return;
    }
  }
}

void linkForMac(const std::string &object, const LinkOptions &options, const Program &program) {
  bool usesObjects = hasOwnRuntime(options.target);
  bool usesApple = hasAppleTools();
  std::string machine = "x86_64";
  if (options.target.isArm) {
    machine = "arm64";
  }
  std::string output = fs::absolute(options.output).string();
  std::vector<std::string> command = {"/usr/bin/clang++", "-arch", machine, "-mmacosx-version-min=13.3",
                                      "-Wl,-dead_strip", "-o", output, object};
  if (!usesApple) {
    std::string root = platformFile(options.target, "libSystem.tbd").parent_path().string();
    command = {"ld64.lld", "-arch", machine, "-platform_version", "macos", "13.3", "13.3", "-syslibroot", root,
               "-dead_strip", "-adhoc_codesign", "-o", output, object};
  }
  if (options.kind == OutputKind::SharedLibrary) {
    std::string installName = "@rpath/" + options.output.filename().string();
    if (usesApple) {
      command.insert(command.end(), {"-dynamiclib", "-Wl,-install_name," + installName});
    } else {
      command.insert(command.end(), {"-dylib", "-install_name", installName});
    }
    for (const auto &[name, function] : program.foreignExports) {
      if (usesApple) {
        command.push_back("-Wl,-exported_symbol,_" + name);
      } else {
        command.insert(command.end(), {"-exported_symbol", "_" + name});
      }
    }
  }
  addLibraries(command, options, program);
  if (usesObjects && usesApple) {
    command.push_back(runtimeFile("runtime.o").string());
    if (program.usesSecurity) {
      for (const char *name : {"secure.o", "libssl.a", "libcrypto.a"}) {
        command.push_back(runtimeFile(name).string());
      }
    }
  } else {
    for (const std::string &path : runtimeArchives(options.target, program)) {
      command.push_back(path);
    }
  }
  if (!usesApple) {
    command.push_back(platformFile(options.target, "libc++.tbd").string());
    command.push_back(platformFile(options.target, "libSystem.tbd").string());
    runBuiltIn(command);
    return;
  }
  if (program.usesSecurity) {
    command.push_back("-Wl,-w");
  }
  if (runCommand(command) != 0) {
    throw std::runtime_error("linking failed");
  }
  if (options.keepsDebugInfo) {
    keepDebugInfo(options.output);
  }
}

[[noreturn]] void failArchive(const std::string &action, const std::string &path, llvm::Error problem) {
  throw std::runtime_error("cannot " + action + " " + path + ": " + llvm::toString(std::move(problem)));
}

void writeStaticLibrary(const std::string &object, const LinkOptions &options, const Program &program) {
  const Target &target = options.target;
  std::vector<std::string> paths = {object};
  llvm::object::Archive::Kind kind = llvm::object::Archive::K_GNU;
  if (target.system == System::MacOS) {
    kind = llvm::object::Archive::K_DARWIN;
    if (!hasOwnRuntime(target)) {
      for (const std::string &path : runtimeArchives(target, program)) {
        paths.push_back(path);
      }
    } else {
      paths.push_back(runtimeFile("runtime.o").string());
      if (program.usesSecurity) {
        paths.insert(paths.end(), {runtimeFile("secure.o").string(), runtimeFile("libssl.a").string(),
                                   runtimeFile("libcrypto.a").string()});
      }
    }
  } else {
    for (const std::string &path : runtimeArchives(target, program)) {
      paths.push_back(path);
    }
    std::vector<const char *> names = {"libc++.a", "libc++abi.a", "libunwind.a"};
    if (target.system == System::Windows) {
      names = {"c++.lib", "c++abi.lib", "unwind.lib"};
    }
    if (target.system == System::Web) {
      names.pop_back();
    }
    for (const char *name : names) {
      paths.push_back(platformFile(target, name).string());
    }
  }
  paths.insert(paths.end(), options.objects.begin(), options.objects.end());

  std::vector<llvm::NewArchiveMember> members;
  std::vector<std::unique_ptr<llvm::MemoryBuffer>> buffers;
  std::vector<std::unique_ptr<llvm::object::Archive>> archives;
  for (const std::string &path : paths) {
    if (!path.ends_with(".a") && !path.ends_with(".lib")) {
      llvm::Expected<llvm::NewArchiveMember> member = llvm::NewArchiveMember::getFile(path, true);
      if (!member) {
        failArchive("read", path, member.takeError());
      }
      if (path == object) {
        member->MemberName = "program.o";
      }
      members.push_back(std::move(*member));
      continue;
    }
    llvm::ErrorOr<std::unique_ptr<llvm::MemoryBuffer>> buffer = llvm::MemoryBuffer::getFile(path);
    if (!buffer) {
      throw std::runtime_error("cannot read " + path + ": " + buffer.getError().message());
    }
    buffers.push_back(std::move(*buffer));
    llvm::Expected<std::unique_ptr<llvm::object::Archive>> archive =
        llvm::object::Archive::create(buffers.back()->getMemBufferRef());
    if (!archive) {
      failArchive("read", path, archive.takeError());
    }
    archives.push_back(std::move(*archive));
    llvm::Error problem = llvm::Error::success();
    for (const llvm::object::Archive::Child &child : archives.back()->children(problem)) {
      llvm::Expected<llvm::NewArchiveMember> member = llvm::NewArchiveMember::getOldMember(child, true);
      if (!member) {
        failArchive("read", path, member.takeError());
      }
      members.push_back(std::move(*member));
    }
    if (problem) {
      failArchive("read", path, std::move(problem));
    }
  }
  std::string output = options.output.string();
  if (llvm::Error problem =
          llvm::writeArchive(output, members, llvm::SymtabWritingMode::NormalSymtab, kind, true, false)) {
    failArchive("write", output, std::move(problem));
  }
}

void saveHeader(const LinkOptions &options, const Program &program) {
  std::string name = options.output.stem().string();
  if (name.starts_with("lib") && name.size() > 3) {
    name = name.substr(3);
  }
  fs::path path = options.output.parent_path() / (name + ".h");
  std::ofstream output(path, std::ios::binary);
  output << writeHeader(program, name);
  if (!output.flush()) {
    throw std::runtime_error("cannot write " + path.string());
  }
}

}

std::string outputName(const std::string &name, OutputKind kind, const Target &target) {
  if (kind == OutputKind::StaticLibrary) {
    return "lib" + name + ".a";
  }
  if (kind == OutputKind::SharedLibrary) {
    if (target.system == System::MacOS) {
      return "lib" + name + ".dylib";
    }
    if (target.system == System::Windows) {
      return name + ".dll";
    }
    if (target.system == System::Web) {
      return name + ".wasm";
    }
    return "lib" + name + ".so";
  }
  if (target.system == System::Windows) {
    return name + ".exe";
  }
  if (target.system == System::Web) {
    return name + ".wasm";
  }
  return name;
}

void link(const std::string &object, const LinkOptions &options, const Program &program) {
  if (options.kind == OutputKind::StaticLibrary) {
    writeStaticLibrary(object, options, program);
  } else if (options.target.system == System::MacOS) {
    linkForMac(object, options, program);
  } else if (options.target.system == System::Linux) {
    linkForLinux(object, options, program);
  } else if (options.target.system == System::Windows) {
    linkForWindows(object, options, program);
  } else {
    linkForWeb(object, options, program);
  }
  if (options.kind != OutputKind::Program) {
    saveHeader(options, program);
  }
}

}
