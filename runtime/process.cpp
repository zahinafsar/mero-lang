#ifndef _WIN32

#include "system.hpp"
#include "text.hpp"

#include "platform.hpp"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

#ifdef __APPLE__
#include <crt_externs.h>
#include <mach-o/dyld.h>
#endif
#ifndef __wasm__
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#endif

extern char **environ;

namespace mero {

namespace {

struct SignalName {
  int number;
  const char *name;
};

const SignalName signalNames[] = {
    {SIGHUP, "SIGHUP"},   {SIGINT, "SIGINT"},   {SIGQUIT, "SIGQUIT"}, {SIGILL, "SIGILL"},     {SIGTRAP, "SIGTRAP"},
    {SIGABRT, "SIGABRT"}, {SIGFPE, "SIGFPE"},   {SIGKILL, "SIGKILL"}, {SIGBUS, "SIGBUS"},     {SIGSEGV, "SIGSEGV"},
    {SIGSYS, "SIGSYS"},   {SIGPIPE, "SIGPIPE"}, {SIGALRM, "SIGALRM"}, {SIGTERM, "SIGTERM"},   {SIGURG, "SIGURG"},
    {SIGSTOP, "SIGSTOP"}, {SIGTSTP, "SIGTSTP"}, {SIGCONT, "SIGCONT"}, {SIGCHLD, "SIGCHLD"},   {SIGTTIN, "SIGTTIN"},
    {SIGTTOU, "SIGTTOU"}, {SIGIO, "SIGIO"},     {SIGXCPU, "SIGXCPU"}, {SIGXFSZ, "SIGXFSZ"},   {SIGVTALRM, "SIGVTALRM"},
    {SIGPROF, "SIGPROF"}, {SIGWINCH, "SIGWINCH"}, {SIGUSR1, "SIGUSR1"}, {SIGUSR2, "SIGUSR2"},
};

volatile sig_atomic_t pendingSignals[NSIG] = {};
[[maybe_unused]] bool watchesSignals = false;
thread_local int pipes[3] = {-1, -1, -1};
thread_local std::string captured[2];
[[maybe_unused]] int argumentCount = 0;
[[maybe_unused]] char **argumentValues = nullptr;

#ifndef __wasm__

void onSignal(int number) {
  pendingSignals[number] = 1;
}

void closePipe(int &descriptor) {
  if (descriptor != -1) {
    close(descriptor);
    descriptor = -1;
  }
}

bool openPipe(int (&ends)[2]) {
  if (pipe(ends) == -1) {
    setFailure(errno);
    return false;
  }
  fcntl(ends[0], F_SETFD, FD_CLOEXEC);
  fcntl(ends[1], F_SETFD, FD_CLOEXEC);
#ifdef F_SETNOSIGPIPE
  fcntl(ends[1], F_SETNOSIGPIPE, 1);
#endif
  return true;
}

std::vector<std::string> readTexts(const Array *array) {
  std::vector<std::string> result;
  const auto *texts = reinterpret_cast<const Text *>(array->data);
  for (int64_t index = 0; index < array->length; index++) {
    result.emplace_back(texts[index].data, static_cast<size_t>(bytesOf(texts[index].length)));
  }
  return result;
}

std::vector<char *> pointersTo(std::vector<std::string> &texts) {
  std::vector<char *> result;
  for (std::string &text : texts) {
    result.push_back(text.data());
  }
  result.push_back(nullptr);
  return result;
}

bool hasZero(const std::vector<std::string> &texts) {
  return std::any_of(texts.begin(), texts.end(),
                     [](const std::string &text) { return text.find('\0') != std::string::npos; });
}

#endif

Array *createPermanentArray(const std::vector<const char *> &values) {
  auto *array = static_cast<Array *>(std::malloc(sizeof(Array)));
  auto *texts = static_cast<Text *>(std::malloc(std::max<size_t>(values.size(), 1) * sizeof(Text)));
  if (array == nullptr || texts == nullptr) {
    fail("out of memory", librarySite());
  }
  for (size_t index = 0; index < values.size(); index++) {
    texts[index] = packText(staticText(values[index]));
  }
  int64_t length = static_cast<int64_t>(values.size());
  *array = {reinterpret_cast<char *>(texts), length, length, nullptr};
  return array;
}

}

bool isInterrupted() {
  for (const SignalName &entry : signalNames) {
    if (pendingSignals[entry.number] != 0) {
      return true;
    }
  }
  return false;
}

bool awaitReadable(int descriptor) {
#ifndef __wasm__
  while (watchesSignals) {
    if (isInterrupted()) {
      return false;
    }
    pollfd waiting = {descriptor, POLLIN, 0};
    if (poll(&waiting, 1, -1) != -1 || errno != EINTR) {
      return true;
    }
  }
#else
  static_cast<void>(descriptor);
#endif
  return true;
}

}

using namespace mero;

extern "C" {

void mero_keep_arguments(int32_t count, char **values) {
  argumentCount = count;
  argumentValues = values;
}

Array *mero_program_arguments() {
  std::vector<const char *> values;
#ifndef __wasm__
  int count = argumentCount;
  char **all = argumentValues;
#ifdef __APPLE__
  count = *_NSGetArgc();
  all = *_NSGetArgv();
#endif
  for (int index = 1; index < count; index++) {
    values.push_back(all[index]);
  }
#endif
  return createPermanentArray(values);
}

Text mero_find_executable_path() {
#ifdef __linux__
  char path[PATH_MAX];
  ssize_t length = readlink("/proc/self/exe", path, sizeof(path));
  if (length > 0) {
    return copyText({path, static_cast<size_t>(length)});
  }
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string buffer(size, '\0');
  if (_NSGetExecutablePath(buffer.data(), &size) == 0) {
    char *path = realpath(buffer.c_str(), nullptr);
    if (path != nullptr) {
      Text result = copyText(path);
      std::free(path);
      return result;
    }
  }
#endif
  return {"", 0};
}

int32_t mero_has_variable(const char *name, int64_t length) {
  return std::getenv(std::string(name, static_cast<size_t>(length)).c_str()) != nullptr;
}

Text mero_read_variable(const char *name, int64_t length) {
  return staticText(std::getenv(std::string(name, static_cast<size_t>(length)).c_str()));
}

void mero_change_variable(const char *name, int64_t length, const char *value, int64_t valueLength, int32_t removes) {
  clearFailure();
  std::string key(name, static_cast<size_t>(length));
  std::string entry = key + "=" + std::string(value, static_cast<size_t>(valueLength));
  if (key.empty() || key.find('=') != std::string::npos || entry.find('\0') != std::string::npos) {
    setFailure(EINVAL);
    return;
  }
  unsetenv(key.c_str());
  if (removes == 0 && putenv(strdup(entry.c_str())) != 0) {
    setFailure(errno);
  }
}

Array *mero_list_variables() {
  int64_t count = 0;
  while (environ != nullptr && environ[count] != nullptr) {
    count++;
  }
  Array *array = createArray(count, sizeof(Text), false, librarySite());
  auto *texts = reinterpret_cast<Text *>(array->data);
  for (int64_t index = 0; index < count; index++) {
    texts[index] = packText({environ[index], static_cast<int64_t>(std::strcspn(environ[index], "="))});
  }
  return array;
}

[[noreturn]] void mero_exit_process(int32_t code) {
  endProcess(code);
}

double mero_find_process_id() {
#ifdef __wasi__
  return 1;
#else
  return getpid();
#endif
}

Text mero_find_current_directory() {
  clearFailure();
  char buffer[PATH_MAX];
  if (getcwd(buffer, sizeof(buffer)) == nullptr) {
    setFailure(errno);
    return {"", 0};
  }
  return copyText(buffer);
}

void mero_enter_directory(const char *path, int64_t length) {
  clearFailure();
  std::string text(path, static_cast<size_t>(length));
  if (text.find('\0') != std::string::npos) {
    setFailure(EINVAL);
  } else if (chdir(text.c_str()) == -1) {
    setFailure(errno);
  }
}

int32_t mero_signal_number(const char *name, int64_t length) {
  std::string_view text(name, static_cast<size_t>(length));
  for (const SignalName &entry : signalNames) {
    if (text == entry.name) {
      return entry.number;
    }
  }
  return 0;
}

Text mero_signal_text(int32_t number) {
  for (const SignalName &entry : signalNames) {
    if (entry.number == number) {
      return staticText(entry.name);
    }
  }
  return staticText("SIGUNKNOWN");
}

void mero_handle_signal(int32_t number, int32_t mode) {
  clearFailure();
#ifndef __wasm__
  struct sigaction action = {};
  sigemptyset(&action.sa_mask);
  action.sa_handler = onSignal;
  action.sa_flags = SA_RESTART;
  watchesSignals = watchesSignals || mode == 0;
  if (mode == 1) {
    action.sa_handler = SIG_IGN;
  } else if (mode == 2) {
    action.sa_handler = SIG_DFL;
  }
  if (sigaction(number, &action, nullptr) == -1) {
    setFailure(errno);
  }
  if (mode != 0) {
    pendingSignals[number] = 0;
  }
#else
  setFailure(ENOTSUP);
#endif
}

int32_t mero_take_signal() {
  for (const SignalName &entry : signalNames) {
    if (pendingSignals[entry.number] != 0) {
      pendingSignals[entry.number] = 0;
      return entry.number;
    }
  }
  return 0;
}

int32_t mero_await_signal() {
  std::fflush(stdout);
#ifndef __wasm__
  sigset_t all;
  sigset_t previous;
  sigfillset(&all);
  sigprocmask(SIG_BLOCK, &all, &previous);
  while (!isInterrupted()) {
    sigsuspend(&previous);
  }
  sigprocmask(SIG_SETMASK, &previous, nullptr);
#endif
  return mero_take_signal();
}

void mero_send_signal(double process, int32_t number) {
  clearFailure();
#ifndef __wasm__
  if (kill(static_cast<pid_t>(process), number) == -1) {
    setFailure(errno);
  }
#else
  setFailure(ENOTSUP);
#endif
}

int32_t mero_pause_for(double milliseconds) {
  std::fflush(stdout);
  if (!(milliseconds > 0)) {
    return !isInterrupted();
  }
  milliseconds = std::min(milliseconds, 1e15);
  timespec rest = {};
  rest.tv_sec = static_cast<time_t>(milliseconds / 1000);
  rest.tv_nsec = static_cast<long>(std::fmod(milliseconds, 1000) * 1e6);
  while (!isInterrupted()) {
    if (nanosleep(&rest, &rest) == 0) {
      return 1;
    }
  }
  return 0;
}

double mero_spawn_process(const char *program, int64_t length, const Array *arguments, const char *directory,
                           int64_t directoryLength, const Array *variables, int32_t modes) {
  clearFailure();
#ifdef __wasm__
  setFailure(ENOTSUP);
  return 0;
#else
  std::vector<std::string> values = readTexts(arguments);
  values.insert(values.begin(), std::string(program, static_cast<size_t>(length)));
  std::string folder(directory, static_cast<size_t>(directoryLength));
  std::vector<std::string> added = readTexts(variables);
  if (hasZero(values) || hasZero(added) || hasZero({folder})) {
    setFailure(EINVAL);
    return 0;
  }
  std::vector<std::string> environment;
  for (char **entry = environ; *entry != nullptr; entry++) {
    size_t size = std::strcspn(*entry, "=") + 1;
    bool isReplaced = std::any_of(added.begin(), added.end(), [&](const std::string &other) {
      return other.compare(0, size, *entry, size) == 0;
    });
    if (!isReplaced) {
      environment.emplace_back(*entry);
    }
  }
  environment.insert(environment.end(), added.begin(), added.end());

  std::fflush(stdout);
  posix_spawn_file_actions_t actions;
  posix_spawn_file_actions_init(&actions);
  posix_spawnattr_t attributes;
  posix_spawnattr_init(&attributes);
  sigset_t defaults;
  sigemptyset(&defaults);
  for (const SignalName &entry : signalNames) {
    struct sigaction current = {};
    if (sigaction(entry.number, nullptr, &current) == 0 && current.sa_handler == SIG_IGN) {
      continue;
    }
    sigaddset(&defaults, entry.number);
  }
  posix_spawnattr_setsigdefault(&attributes, &defaults);
  posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGDEF);
  if (!folder.empty()) {
    posix_spawn_file_actions_addchdir_np(&actions, folder.c_str());
  }
  int childEnds[3] = {-1, -1, -1};
  bool isReady = true;
  for (int index = 0; index < 3 && isReady; index++) {
    int mode = (modes >> (index * 2)) & 3;
    if (mode == 1) {
      int ends[2];
      isReady = openPipe(ends);
      if (isReady) {
        int ours = 0;
        if (index == 0) {
          ours = 1;
        }
        pipes[index] = ends[ours];
        childEnds[index] = ends[1 - ours];
        posix_spawn_file_actions_adddup2(&actions, childEnds[index], index);
      }
    } else if (mode == 2) {
      int flags = O_WRONLY;
      if (index == 0) {
        flags = O_RDONLY;
      }
      posix_spawn_file_actions_addopen(&actions, index, "/dev/null", flags, 0);
    }
  }
  pid_t process = 0;
  if (isReady) {
    std::vector<char *> argumentPointers = pointersTo(values);
    std::vector<char *> environmentPointers = pointersTo(environment);
    int problem = posix_spawnp(&process, values[0].c_str(), &actions, &attributes, argumentPointers.data(),
                               environmentPointers.data());
    if (problem != 0) {
      setFailure(problem);
      isReady = false;
    }
  }
  posix_spawn_file_actions_destroy(&actions);
  posix_spawnattr_destroy(&attributes);
  for (int index = 0; index < 3; index++) {
    closePipe(childEnds[index]);
    if (!isReady) {
      closePipe(pipes[index]);
    }
  }
  if (!isReady) {
    return 0;
  }
  return process;
#endif
}

int32_t mero_take_pipe(int32_t index) {
  return std::exchange(pipes[index], -1);
}

double mero_await_process(double process) {
  clearFailure();
#ifndef __wasm__
  int status = 0;
  while (true) {
    int flags = 0;
    if (watchesSignals) {
      flags = WNOHANG;
    }
    pid_t found = waitpid(static_cast<pid_t>(process), &status, flags);
    if (found > 0) {
      break;
    }
    if (found == -1 && errno != EINTR) {
      setFailure(errno);
      return 0;
    }
    if (isInterrupted()) {
      setFailure(EINTR);
      return 0;
    }
    if (found == 0) {
      timespec rest = {0, 5000000};
      nanosleep(&rest, nullptr);
    }
  }
  if (WIFSIGNALED(status)) {
    return -WTERMSIG(status);
  }
  return WEXITSTATUS(status);
#else
  setFailure(ENOTSUP);
  return 0;
#endif
}

void mero_exchange_output(const char *input, int64_t length) {
  clearFailure();
  captured[0].clear();
  captured[1].clear();
#ifndef __wasm__
  size_t written = 0;
  size_t size = static_cast<size_t>(length);
  if (pipes[0] != -1) {
    fcntl(pipes[0], F_SETFL, O_NONBLOCK);
  }
  std::vector<char> buffer(65536);
  while (true) {
    if (pipes[0] != -1 && written == size) {
      closePipe(pipes[0]);
    }
    if (pipes[0] == -1 && pipes[1] == -1 && pipes[2] == -1) {
      break;
    }
    pollfd waiting[3] = {{pipes[0], POLLOUT, 0}, {pipes[1], POLLIN, 0}, {pipes[2], POLLIN, 0}};
    if (poll(waiting, 3, -1) == -1) {
      if (errno == EINTR && !isInterrupted()) {
        continue;
      }
      setFailure(errno);
      break;
    }
    if (waiting[0].revents != 0) {
      ssize_t count = writeQuietly(pipes[0], input + written, size - written);
      if (count >= 0) {
        written += static_cast<size_t>(count);
      } else if (errno != EAGAIN && errno != EINTR) {
        closePipe(pipes[0]);
      }
    }
    for (int index = 1; index < 3; index++) {
      if (waiting[index].revents == 0) {
        continue;
      }
      ssize_t count = read(pipes[index], buffer.data(), buffer.size());
      if (count > 0) {
        captured[index - 1].append(buffer.data(), static_cast<size_t>(count));
      } else if (count == 0 || (errno != EINTR && errno != EAGAIN)) {
        closePipe(pipes[index]);
      }
    }
  }
  for (int &descriptor : pipes) {
    closePipe(descriptor);
  }
#endif
}

Text mero_take_output(int32_t index) {
  Text result = copyText(captured[index]);
  captured[index] = std::string();
  return result;
}

}

#endif
