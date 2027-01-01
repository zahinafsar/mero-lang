#ifdef _WIN32

#include "windows.hpp"

#include "platform.hpp"
#include "system.hpp"
#include "text.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <io.h>

namespace mero {

namespace {

struct SignalName {
  int number;
  const char *name;
};

const SignalName signalNames[] = {
    {SIGINT, "SIGINT"},   {SIGTERM, "SIGTERM"}, {SIGABRT, "SIGABRT"}, {SIGFPE, "SIGFPE"},
    {SIGILL, "SIGILL"},   {SIGSEGV, "SIGSEGV"}, {SIGBREAK, "SIGBREAK"}, {9, "SIGKILL"}, {1, "SIGHUP"},
};

struct Child {
  HANDLE handle = nullptr;
  int signal = 0;
};

std::atomic<int> pendingSignals[NSIG] = {};
std::atomic<bool> watchesSignals = false;
std::mutex childGuard;
std::map<DWORD, Child> children;
thread_local int pipes[3] = {-1, -1, -1};
thread_local std::string captured[2];

HANDLE signalEvent() {
  static HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  return event;
}

void onSignal(int number) {
  std::signal(number, onSignal);
  pendingSignals[number] = 1;
  SetEvent(signalEvent());
}

Array *createPermanentTexts(const std::vector<std::string> &values) {
  auto *array = static_cast<Array *>(std::malloc(sizeof(Array)));
  auto *texts = static_cast<Text *>(std::malloc(std::max<size_t>(values.size(), 1) * sizeof(Text)));
  if (array == nullptr || texts == nullptr) {
    fail("out of memory", librarySite());
  }
  for (size_t index = 0; index < values.size(); index++) {
    texts[index] = packText(staticText(_strdup(values[index].c_str())));
  }
  int64_t length = static_cast<int64_t>(values.size());
  *array = {reinterpret_cast<char *>(texts), length, length, nullptr};
  return array;
}

std::vector<std::string> readTexts(const Array *array) {
  std::vector<std::string> result;
  const auto *texts = reinterpret_cast<const Text *>(array->data);
  for (int64_t index = 0; index < array->length; index++) {
    result.emplace_back(texts[index].data, static_cast<size_t>(bytesOf(texts[index].length)));
  }
  return result;
}

bool hasZero(const std::vector<std::string> &texts) {
  return std::any_of(texts.begin(), texts.end(),
                     [](const std::string &text) { return text.find('\0') != std::string::npos; });
}

std::string quoteArgument(const std::string &argument) {
  if (!argument.empty() && argument.find_first_of(" \t\n\v\"") == std::string::npos) {
    return argument;
  }
  std::string result = "\"";
  size_t slashes = 0;
  for (char character : argument) {
    if (character == '\\') {
      slashes++;
      continue;
    }
    if (character == '"') {
      result.append(slashes * 2 + 1, '\\');
    } else {
      result.append(slashes, '\\');
    }
    slashes = 0;
    result += character;
  }
  result.append(slashes * 2, '\\');
  return result + "\"";
}

std::string upperCase(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char character) {
    return static_cast<char>(std::toupper(character));
  });
  return text;
}

std::wstring mergeEnvironment(const std::vector<std::string> &added) {
  std::map<std::string, std::string> entries;
  auto add = [&](const std::string &entry) {
    size_t end = entry.find('=', 1);
    if (end != std::string::npos) {
      entries[upperCase(entry.substr(0, end))] = entry;
    }
  };
  wchar_t *all = GetEnvironmentStringsW();
  for (const wchar_t *entry = all; *entry != L'\0'; entry += std::wcslen(entry) + 1) {
    add(plainText(entry));
  }
  FreeEnvironmentStringsW(all);
  for (const std::string &entry : added) {
    add(entry);
  }
  std::wstring result;
  for (const auto &[name, entry] : entries) {
    result += wideText(entry);
    result += L'\0';
  }
  result += L'\0';
  return result;
}

void closeHandle(HANDLE &handle) {
  if (handle != nullptr) {
    CloseHandle(handle);
    handle = nullptr;
  }
}

void closePipe(int &descriptor) {
  if (descriptor != -1) {
    _close(descriptor);
    descriptor = -1;
  }
}

bool openPipe(int index, HANDLE &childEnd) {
  SECURITY_ATTRIBUTES attributes = {sizeof(attributes), nullptr, FALSE};
  HANDLE reader = nullptr;
  HANDLE writer = nullptr;
  if (CreatePipe(&reader, &writer, &attributes, 65536) == 0) {
    setFailure(errorCodeOf(GetLastError()));
    return false;
  }
  if (index == 0) {
    childEnd = reader;
    pipes[index] = _open_osfhandle(reinterpret_cast<intptr_t>(writer), _O_WRONLY | _O_BINARY | _O_NOINHERIT);
  } else {
    childEnd = writer;
    pipes[index] = _open_osfhandle(reinterpret_cast<intptr_t>(reader), _O_RDONLY | _O_BINARY | _O_NOINHERIT);
  }
  SetHandleInformation(childEnd, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT);
  return true;
}

HANDLE openNothing(int index) {
  SECURITY_ATTRIBUTES attributes = {sizeof(attributes), nullptr, TRUE};
  DWORD access = GENERIC_WRITE;
  if (index == 0) {
    access = GENERIC_READ;
  }
  HANDLE handle = CreateFileW(L"NUL", access, FILE_SHARE_READ | FILE_SHARE_WRITE, &attributes, OPEN_EXISTING, 0, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    return nullptr;
  }
  return handle;
}

HANDLE inheritStandard(int index) {
  const DWORD names[] = {STD_INPUT_HANDLE, STD_OUTPUT_HANDLE, STD_ERROR_HANDLE};
  HANDLE own = GetStdHandle(names[index]);
  HANDLE copy = nullptr;
  if (own == nullptr || own == INVALID_HANDLE_VALUE) {
    return openNothing(index);
  }
  if (DuplicateHandle(GetCurrentProcess(), own, GetCurrentProcess(), &copy, 0, TRUE, DUPLICATE_SAME_ACCESS) == 0) {
    return openNothing(index);
  }
  return copy;
}

void readPipe(int descriptor, std::string &target) {
  std::vector<char> buffer(65536);
  while (true) {
    int count = _read(descriptor, buffer.data(), static_cast<unsigned>(buffer.size()));
    if (count <= 0) {
      return;
    }
    target.append(buffer.data(), static_cast<size_t>(count));
  }
}

}

bool isInterrupted() {
  return std::any_of(std::begin(signalNames), std::end(signalNames),
                     [](const SignalName &entry) { return pendingSignals[entry.number] != 0; });
}

bool awaitReadable(int) {
  return !isInterrupted();
}

}

using namespace mero;

extern "C" {

void mero_keep_arguments(int32_t, char **) {}

Array *mero_program_arguments() {
  std::vector<std::string> values;
  std::wstring_view line = GetCommandLineW();
  size_t position = 0;
  bool isFirst = true;
  while (position < line.size()) {
    while (position < line.size() && (line[position] == L' ' || line[position] == L'\t')) {
      position++;
    }
    if (position == line.size() && !isFirst) {
      break;
    }
    std::wstring value;
    bool isQuoted = false;
    while (position < line.size() && (isQuoted || (line[position] != L' ' && line[position] != L'\t'))) {
      size_t slashes = 0;
      while (position < line.size() && line[position] == L'\\' && !isFirst) {
        slashes++;
        position++;
      }
      if (position < line.size() && line[position] == L'"') {
        value.append(slashes / 2, L'\\');
        if (slashes % 2 == 1) {
          value += L'"';
        } else if (isQuoted && position + 1 < line.size() && line[position + 1] == L'"') {
          value += L'"';
          position++;
        } else {
          isQuoted = !isQuoted;
        }
        position++;
        continue;
      }
      value.append(slashes, L'\\');
      if (slashes == 0) {
        value += line[position];
        position++;
      }
    }
    if (!isFirst) {
      values.push_back(plainText(value));
    }
    isFirst = false;
  }
  return createPermanentTexts(values);
}

Text mero_find_executable_path() {
  std::wstring buffer(32768, L'\0');
  buffer.resize(GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size())));
  return copyText(plainPath(buffer));
}

int32_t mero_has_variable(const char *name, int64_t length) {
  std::wstring key = wideText({name, static_cast<size_t>(length)});
  SetLastError(ERROR_SUCCESS);
  return GetEnvironmentVariableW(key.c_str(), nullptr, 0) != 0 || GetLastError() != ERROR_ENVVAR_NOT_FOUND;
}

Text mero_read_variable(const char *name, int64_t length) {
  std::wstring key = wideText({name, static_cast<size_t>(length)});
  std::wstring value(GetEnvironmentVariableW(key.c_str(), nullptr, 0), L'\0');
  value.resize(GetEnvironmentVariableW(key.c_str(), value.data(), static_cast<DWORD>(value.size())));
  return staticText(_strdup(plainText(value).c_str()));
}

void mero_change_variable(const char *name, int64_t length, const char *value, int64_t valueLength, int32_t removes) {
  clearFailure();
  std::string key(name, static_cast<size_t>(length));
  std::string text(value, static_cast<size_t>(valueLength));
  if (key.empty() || key.find('=') != std::string::npos || hasZero({key, text})) {
    setFailure(EINVAL);
    return;
  }
  std::wstring wide = wideText(text);
  const wchar_t *given = wide.c_str();
  if (removes != 0) {
    given = nullptr;
  }
  if (SetEnvironmentVariableW(wideText(key).c_str(), given) == 0 && removes == 0) {
    setFailure(errorCodeOf(GetLastError()));
  }
}

Array *mero_list_variables() {
  std::vector<std::string> names;
  wchar_t *all = GetEnvironmentStringsW();
  for (const wchar_t *entry = all; *entry != L'\0'; entry += std::wcslen(entry) + 1) {
    std::string text = plainText(entry);
    size_t end = text.find('=');
    if (end != 0 && end != std::string::npos) {
      names.push_back(text.substr(0, end));
    }
  }
  FreeEnvironmentStringsW(all);
  Array *array = createArray(static_cast<int64_t>(names.size()), sizeof(Text), false, librarySite());
  auto *texts = reinterpret_cast<Text *>(array->data);
  for (size_t index = 0; index < names.size(); index++) {
    texts[index] = packText(staticText(_strdup(names[index].c_str())));
  }
  return array;
}

[[noreturn]] void mero_exit_process(int32_t code) {
  endProcess(code);
}

double mero_find_process_id() {
  return GetCurrentProcessId();
}

Text mero_find_current_directory() {
  clearFailure();
  std::wstring buffer(GetCurrentDirectoryW(0, nullptr), L'\0');
  DWORD length = GetCurrentDirectoryW(static_cast<DWORD>(buffer.size()), buffer.data());
  if (length == 0) {
    setFailure(errorCodeOf(GetLastError()));
    return {"", 0};
  }
  buffer.resize(length);
  return copyText(plainPath(buffer));
}

void mero_enter_directory(const char *path, int64_t length) {
  clearFailure();
  std::string text(path, static_cast<size_t>(length));
  if (hasZero({text})) {
    setFailure(EINVAL);
  } else if (SetCurrentDirectoryW(wideText(text).c_str()) == 0) {
    setFailure(errorCodeOf(GetLastError()));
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
  void (*handler)(int) = onSignal;
  if (mode == 1) {
    handler = SIG_IGN;
  } else if (mode == 2) {
    handler = SIG_DFL;
  }
  signalEvent();
  watchesSignals = watchesSignals || mode == 0;
  if (std::signal(number, handler) == SIG_ERR) {
    setFailure(EINVAL);
  }
  if (mode != 0) {
    pendingSignals[number] = 0;
  }
}

int32_t mero_take_signal() {
  int32_t found = 0;
  for (const SignalName &entry : signalNames) {
    if (pendingSignals[entry.number].exchange(0) != 0) {
      found = entry.number;
      break;
    }
  }
  if (!isInterrupted()) {
    ResetEvent(signalEvent());
  }
  return found;
}

int32_t mero_await_signal() {
  std::fflush(stdout);
  while (!isInterrupted()) {
    WaitForSingleObject(signalEvent(), INFINITE);
  }
  return mero_take_signal();
}

void mero_send_signal(double process, int32_t number) {
  clearFailure();
  DWORD id = static_cast<DWORD>(process);
  if (id == GetCurrentProcessId() && number != 9) {
    std::raise(number);
    return;
  }
  HANDLE handle = OpenProcess(PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
  if (handle == nullptr) {
    setFailure(ESRCH);
    return;
  }
  if (number != 0) {
    {
      std::lock_guard<std::mutex> lock(childGuard);
      auto child = children.find(id);
      if (child != children.end()) {
        child->second.signal = number;
      }
    }
    if (TerminateProcess(handle, static_cast<UINT>(128 + number)) == 0) {
      setFailure(errorCodeOf(GetLastError()));
    }
  }
  CloseHandle(handle);
}

int32_t mero_pause_for(double milliseconds) {
  std::fflush(stdout);
  if (isInterrupted()) {
    return 0;
  }
  if (!(milliseconds > 0)) {
    return 1;
  }
  double left = std::min(milliseconds, 1e15);
  while (left > 0) {
    double part = std::min(left, 1e9);
    if (WaitForSingleObject(signalEvent(), static_cast<DWORD>(std::ceil(part))) == WAIT_OBJECT_0) {
      return 0;
    }
    left -= part;
  }
  return 1;
}

double mero_spawn_process(const char *program, int64_t length, const Array *arguments, const char *directory,
                           int64_t directoryLength, const Array *variables, int32_t modes) {
  clearFailure();
  std::vector<std::string> values = readTexts(arguments);
  values.insert(values.begin(), std::string(program, static_cast<size_t>(length)));
  std::string folder(directory, static_cast<size_t>(directoryLength));
  std::vector<std::string> added = readTexts(variables);
  if (hasZero(values) || hasZero(added) || hasZero({folder})) {
    setFailure(EINVAL);
    return 0;
  }
  std::string line;
  for (const std::string &value : values) {
    if (!line.empty()) {
      line += ' ';
    }
    line += quoteArgument(value);
  }
  std::fflush(stdout);
  HANDLE ends[3] = {};
  bool isReady = true;
  for (int index = 0; index < 3 && isReady; index++) {
    int mode = (modes >> (index * 2)) & 3;
    if (mode == 1) {
      isReady = openPipe(index, ends[index]);
    } else if (mode == 2) {
      ends[index] = openNothing(index);
    } else {
      ends[index] = inheritStandard(index);
    }
  }
  STARTUPINFOEXW startup = {};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdInput = ends[0];
  startup.StartupInfo.hStdOutput = ends[1];
  startup.StartupInfo.hStdError = ends[2];
  SIZE_T size = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
  std::vector<char> storage(size);
  startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
  InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size);
  UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, ends, sizeof(ends), nullptr,
                            nullptr);
  PROCESS_INFORMATION started = {};
  if (isReady) {
    std::wstring wideLine = wideText(line);
    std::wstring wideFolder = wideText(folder);
    std::wstring environment = mergeEnvironment(added);
    const wchar_t *startFolder = nullptr;
    if (!folder.empty()) {
      startFolder = wideFolder.c_str();
    }
    if (CreateProcessW(nullptr, wideLine.data(), nullptr, nullptr, TRUE,
                       CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT, environment.data(), startFolder,
                       &startup.StartupInfo, &started) == 0) {
      setFailure(errorCodeOf(GetLastError()));
      isReady = false;
    }
  }
  DeleteProcThreadAttributeList(startup.lpAttributeList);
  for (int index = 0; index < 3; index++) {
    closeHandle(ends[index]);
    if (!isReady) {
      closePipe(pipes[index]);
    }
  }
  if (!isReady) {
    return 0;
  }
  CloseHandle(started.hThread);
  std::lock_guard<std::mutex> lock(childGuard);
  children[started.dwProcessId] = {started.hProcess, 0};
  return started.dwProcessId;
}

int32_t mero_take_pipe(int32_t index) {
  return std::exchange(pipes[index], -1);
}

double mero_await_process(double process) {
  clearFailure();
  DWORD id = static_cast<DWORD>(process);
  HANDLE handle = nullptr;
  {
    std::lock_guard<std::mutex> lock(childGuard);
    auto child = children.find(id);
    if (child != children.end()) {
      handle = child->second.handle;
    }
  }
  if (handle == nullptr) {
    setFailure(ECHILD);
    return 0;
  }
  HANDLE waiting[2] = {handle, signalEvent()};
  if (WaitForMultipleObjects(2, waiting, FALSE, INFINITE) != WAIT_OBJECT_0) {
    setFailure(EINTR);
    return 0;
  }
  DWORD code = 0;
  GetExitCodeProcess(handle, &code);
  std::lock_guard<std::mutex> lock(childGuard);
  int signal = children[id].signal;
  children.erase(id);
  CloseHandle(handle);
  if (signal != 0 && code == static_cast<DWORD>(128 + signal)) {
    return -signal;
  }
  return static_cast<int32_t>(code);
}

void mero_exchange_output(const char *input, int64_t length) {
  clearFailure();
  captured[0].clear();
  captured[1].clear();
  std::vector<std::thread> helpers;
  if (pipes[0] != -1) {
    helpers.emplace_back([descriptor = std::exchange(pipes[0], -1), input, length]() {
      const char *data = input;
      int64_t left = length;
      while (left > 0) {
        int count = _write(descriptor, data, static_cast<unsigned>(std::min<int64_t>(left, 65536)));
        if (count <= 0) {
          break;
        }
        data += count;
        left -= count;
      }
      _close(descriptor);
    });
  }
  if (pipes[2] != -1) {
    helpers.emplace_back([descriptor = pipes[2], target = &captured[1]]() { readPipe(descriptor, *target); });
  }
  if (pipes[1] != -1) {
    readPipe(pipes[1], captured[0]);
  }
  for (std::thread &helper : helpers) {
    helper.join();
  }
  for (int &descriptor : pipes) {
    closePipe(descriptor);
  }
}

Text mero_take_output(int32_t index) {
  Text result = copyText(captured[index]);
  captured[index] = std::string();
  return result;
}

}

#endif
