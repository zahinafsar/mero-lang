#include "process.hpp"

#ifdef _WIN32

#include <stdexcept>

#include <windows.h>

namespace trust {

namespace {

std::wstring widen(const std::string &text) {
  int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
  std::wstring result(static_cast<size_t>(size), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), result.data(), size);
  return result;
}

std::string quote(const std::string &value) {
  std::string result = "\"";
  size_t slashes = 0;
  for (char letter : value) {
    if (letter == '\\') {
      slashes++;
      continue;
    }
    if (letter == '"') {
      slashes = slashes * 2 + 1;
    }
    result.append(slashes, '\\');
    result += letter;
    slashes = 0;
  }
  result.append(slashes * 2, '\\');
  return result + "\"";
}

}

std::filesystem::path executablePath() {
  std::wstring buffer(32768, L'\0');
  DWORD size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
  if (size == 0 || size == buffer.size()) {
    throw std::runtime_error("cannot find the trust executable");
  }
  buffer.resize(size);
  return std::filesystem::canonical(buffer);
}

int runCommand(const std::vector<std::string> &command) {
  std::string line;
  for (const std::string &value : command) {
    if (!line.empty()) {
      line += ' ';
    }
    line += quote(value);
  }
  std::wstring program = widen(command[0]);
  std::wstring passed = widen(line);
  STARTUPINFOW start = {};
  start.cb = sizeof(start);
  PROCESS_INFORMATION process = {};
  SetConsoleCtrlHandler(nullptr, FALSE);
  if (!CreateProcessW(program.c_str(), passed.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &start, &process)) {
    throw std::runtime_error("cannot run " + command[0] + ": error " + std::to_string(GetLastError()));
  }
  SetConsoleCtrlHandler(nullptr, TRUE);
  WaitForSingleObject(process.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(process.hProcess, &code);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return static_cast<int>(code);
}

}

#else

#include <cerrno>
#include <climits>
#include <csignal>
#include <cstring>
#include <spawn.h>
#include <stdexcept>
#include <sys/wait.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

extern char **environ;

namespace trust {

std::filesystem::path executablePath() {
#ifdef __APPLE__
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string buffer(size, '\0');
  if (_NSGetExecutablePath(buffer.data(), &size) != 0) {
    throw std::runtime_error("cannot find the trust executable");
  }
  return std::filesystem::canonical(buffer.c_str());
#else
  return std::filesystem::canonical("/proc/self/exe");
#endif
}

int runCommand(const std::vector<std::string> &command) {
  std::vector<std::string> passed = command;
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
    throw std::runtime_error(std::string("cannot run " + command[0] + ": ") + std::strerror(error));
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

#endif
