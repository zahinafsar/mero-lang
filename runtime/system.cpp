#include "lock.hpp"
#include "system.hpp"
#include "text.hpp"

#include "platform.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace mero {

namespace {

thread_local int failure = 0;
thread_local std::string failureDetail;

struct FailureName {
  int code;
  const char *name;
  const char *text;
};

#ifndef EDQUOT
#define EDQUOT 10069
#endif

const FailureName failureNames[] = {
    {EPERM, "EPERM", "Operation not permitted"},
    {ENOENT, "ENOENT", "No such file or directory"},
    {ESRCH, "ESRCH", "No such process"},
    {EINTR, "EINTR", "Interrupted system call"},
    {EIO, "EIO", "Input/output error"},
    {ENXIO, "ENXIO", "Device not configured"},
    {E2BIG, "E2BIG", "Argument list too long"},
    {ENOEXEC, "ENOEXEC", "Exec format error"},
    {EBADF, "EBADF", "Bad file descriptor"},
    {ECHILD, "ECHILD", "No child processes"},
    {ENOMEM, "ENOMEM", "Cannot allocate memory"},
    {EACCES, "EACCES", "Permission denied"},
    {EBUSY, "EBUSY", "Resource busy"},
    {EEXIST, "EEXIST", "File exists"},
    {EXDEV, "EXDEV", "Cross-device link"},
    {ENOTDIR, "ENOTDIR", "Not a directory"},
    {EISDIR, "EISDIR", "Is a directory"},
    {EINVAL, "EINVAL", "Invalid argument"},
    {EMFILE, "EMFILE", "Too many open files"},
    {ENFILE, "ENFILE", "Too many open files in system"},
    {ENOTTY, "ENOTTY", "Inappropriate ioctl for device"},
    {EFBIG, "EFBIG", "File too large"},
    {ENOSPC, "ENOSPC", "No space left on device"},
    {ESPIPE, "ESPIPE", "Illegal seek"},
    {EROFS, "EROFS", "Read-only file system"},
    {EMLINK, "EMLINK", "Too many links"},
    {EPIPE, "EPIPE", "Broken pipe"},
    {EAGAIN, "EAGAIN", "Resource temporarily unavailable"},
    {ENOTSUP, "ENOTSUP", "Operation not supported"},
    {ENAMETOOLONG, "ENAMETOOLONG", "File name too long"},
    {ENOTEMPTY, "ENOTEMPTY", "Directory not empty"},
    {ELOOP, "ELOOP", "Too many levels of symbolic links"},
    {ETXTBSY, "ETXTBSY", "Text file busy"},
    {EDQUOT, "EDQUOT", "Disc quota exceeded"},
    {EOVERFLOW, "EOVERFLOW", "Value too large to be stored in data type"},
    {ENOSYS, "ENOSYS", "Function not implemented"},
    {EPROTO, "EPROTO", "Protocol error"},
    {EADDRINUSE, "EADDRINUSE", "Address already in use"},
    {EADDRNOTAVAIL, "EADDRNOTAVAIL", "Can't assign requested address"},
    {EAFNOSUPPORT, "EAFNOSUPPORT", "Address family not supported by protocol family"},
    {ENETDOWN, "ENETDOWN", "Network is down"},
    {ENETUNREACH, "ENETUNREACH", "Network is unreachable"},
    {ECONNABORTED, "ECONNABORTED", "Software caused connection abort"},
    {ECONNRESET, "ECONNRESET", "Connection reset by peer"},
    {ENOBUFS, "ENOBUFS", "No buffer space available"},
    {EISCONN, "EISCONN", "Socket is already connected"},
    {ENOTCONN, "ENOTCONN", "Socket is not connected"},
    {ETIMEDOUT, "ETIMEDOUT", "Operation timed out"},
    {ECONNREFUSED, "ECONNREFUSED", "Connection refused"},
    {EHOSTUNREACH, "EHOSTUNREACH", "No route to host"},
    {ENOTSOCK, "ENOTSOCK", "Socket operation on non-socket"},
    {EMSGSIZE, "EMSGSIZE", "Message too long"},
    {EALREADY, "EALREADY", "Operation already in progress"},
    {EINPROGRESS, "EINPROGRESS", "Operation now in progress"},
};

class PathText {
public:
  PathText(const char *data, int64_t length) : text(data, static_cast<size_t>(length)) {
    if (text.find('\0') != std::string::npos) {
      failure = EINVAL;
      isValid = false;
    }
  }

  const char *c_str() const {
    return text.c_str();
  }

  std::string text;
  bool isValid = true;
};

int openPath(const PathText &path, OpenMode mode) {
  if (!path.isValid) {
    return -1;
  }
  while (true) {
    int descriptor = openFile(path.c_str(), mode);
    if (descriptor != -1) {
      return descriptor;
    }
    if (errno != EINTR || isInterrupted()) {
      failure = errno;
      return -1;
    }
  }
}

int64_t readSome(int descriptor, char *data, size_t size) {
  while (true) {
    if (!awaitReadable(descriptor)) {
      failure = EINTR;
      return -1;
    }
    int64_t count = readFile(descriptor, data, std::min(size, size_t(1) << 30));
    if (count >= 0) {
      return count;
    }
    if (errno != EINTR || isInterrupted()) {
      failure = errno;
      return -1;
    }
  }
}

bool writeAll(int descriptor, const char *data, size_t size, bool isPipe = false) {
  while (size > 0) {
    size_t part = std::min(size, size_t(1) << 30);
    int64_t count = 0;
    if (isPipe) {
      count = writeQuietly(descriptor, data, part);
    } else {
      count = writeFile(descriptor, data, part);
    }
    if (count >= 0) {
      data += count;
      size -= static_cast<size_t>(count);
    } else if (errno != EINTR || isInterrupted()) {
      failure = errno;
      return false;
    }
  }
  return true;
}

char *growBuffer(char *buffer, size_t size) {
  auto *result = static_cast<char *>(std::realloc(buffer, size));
  if (result == nullptr) {
    fail("out of memory", librarySite());
  }
  return result;
}

struct Contents {
  char *data = nullptr;
  size_t length = 0;
};

template <typename Allocate> Contents readContents(int descriptor, Allocate allocate) {
  FileDetails details;
  if (!describeFile(descriptor, details)) {
    failure = errno;
    return {};
  }
  if (details.kind == 'd') {
    failure = EISDIR;
    return {};
  }
  size_t expected = 0;
  if (details.kind == 'f' && details.size > 0) {
    expected = static_cast<size_t>(details.size);
  }
  if (expected > static_cast<size_t>(maximumLength)) {
    failure = EFBIG;
    return {};
  }
  size_t capacity = expected + 1;
  if (expected == 0) {
    capacity = 65536;
  }
  char *buffer = growBuffer(nullptr, capacity);
  size_t length = 0;
  while (true) {
    if (length == capacity) {
      capacity *= 2;
      buffer = growBuffer(buffer, capacity);
    }
    int64_t count = readSome(descriptor, buffer + length, capacity - length);
    if (count <= 0) {
      break;
    }
    length += static_cast<size_t>(count);
    if (length > static_cast<size_t>(maximumLength)) {
      failure = EFBIG;
      break;
    }
  }
  Contents result;
  if (failure == 0) {
    result.length = length;
    result.data = allocate(length);
    if (length > 0) {
      std::memcpy(result.data, buffer, length);
    }
  }
  std::free(buffer);
  return result;
}

struct Input {
  int descriptor;
  char *buffer = nullptr;
  size_t start = 0;
  size_t end = 0;
  size_t capacity = 0;
  bool isEnded = false;
  bool isPlain = true;
  Text line = {"", 0};
};

bool fill(Input &input) {
  if (input.isEnded) {
    return false;
  }
  if (input.descriptor == 0) {
    std::fflush(stdout);
  }
  if (input.start > 0) {
    std::memmove(input.buffer, input.buffer + input.start, input.end - input.start);
    input.end -= input.start;
    input.start = 0;
  }
  if (input.end == input.capacity) {
    input.capacity = std::max<size_t>(input.capacity * 2, 65536);
    input.buffer = growBuffer(input.buffer, input.capacity);
  }
  int64_t count = readSome(input.descriptor, input.buffer + input.end, input.capacity - input.end);
  if (count <= 0) {
    input.isEnded = count == 0;
    return false;
  }
  input.isPlain = (input.isPlain || input.end == 0) && isPlainText(input.buffer + input.end, count);
  input.end += static_cast<size_t>(count);
  return true;
}

constexpr size_t outputCapacity = 65536;

struct Output {
  FILE *stream = nullptr;
  int descriptor = -1;
  size_t length = 0;
  bool isPipe = false;
  std::unique_ptr<char[]> buffer;
  Output *previous = nullptr;
  Output *next = nullptr;
};

Output *openOutputs = nullptr;
Lock outputGuard;

Output &outputOf(uint64_t handle) {
  return *reinterpret_cast<Output *>(static_cast<uintptr_t>(handle));
}

bool flushOutput(Output &output) {
  if (output.stream != nullptr) {
    if (std::fflush(output.stream) != 0) {
      failure = errno;
      std::clearerr(output.stream);
      return false;
    }
    return true;
  }
  return writeAll(output.descriptor, output.buffer.get(), std::exchange(output.length, 0), output.isPipe);
}

void flushOutputs() {
  std::lock_guard<Lock> lock(outputGuard);
  for (Output *output = openOutputs; output != nullptr; output = output->next) {
    flushOutput(*output);
  }
}

bool putBytes(Output &output, const char *data, size_t size) {
  if (output.stream != nullptr) {
    if (std::fwrite(data, 1, size, output.stream) == size) {
      return true;
    }
    failure = errno;
    std::clearerr(output.stream);
    return false;
  }
  if (size > outputCapacity - output.length) {
    if (!flushOutput(output)) {
      return false;
    }
    if (size >= outputCapacity) {
      return writeAll(output.descriptor, data, size, output.isPipe);
    }
  }
  std::memcpy(output.buffer.get() + output.length, data, size);
  output.length += size;
  return true;
}

FileDetails details;

}

void setFailure(int code) {
  failure = code;
  failureDetail.clear();
}

void setFailure(int code, std::string detail) {
  failure = code;
  failureDetail = std::move(detail);
}

bool hasFailure() {
  return failure != 0;
}

void clearFailure() {
  failure = 0;
}

Text copyText(std::string_view text) {
  if (text.empty()) {
    return {"", 0};
  }
  if (text.size() > static_cast<size_t>(maximumLength)) {
    fail("this string is too long", librarySite());
  }
  char *data = allocateText(static_cast<int64_t>(text.size()), librarySite());
  std::memcpy(data, text.data(), text.size());
  return {data, static_cast<int64_t>(text.size())};
}

Text staticText(const char *text) {
  return {text, static_cast<int64_t>(std::strlen(text))};
}

}

using namespace mero;

extern "C" {

int32_t mero_has_failed() {
  if (failure != 0) {
    return 1;
  }
  return 0;
}

int32_t mero_take_failure() {
  int result = failure;
  failure = 0;
  return result;
}

Text mero_failure_code(int32_t code) {
  for (const FailureName &entry : failureNames) {
    if (entry.code == code) {
      return staticText(entry.name);
    }
  }
  return staticText("EUNKNOWN");
}

Text mero_failure_text(int32_t code) {
  if (!failureDetail.empty()) {
    return copyText(std::exchange(failureDetail, ""));
  }
  for (const FailureName &entry : failureNames) {
    if (entry.code == code) {
      return copyText(entry.text);
    }
  }
  return copyText(std::strerror(code));
}

Array *mero_text_bytes(const char *data, int64_t length) {
  Array *array = createArray(length, 1, false, librarySite());
  if (length > 0) {
    std::memcpy(array->data, data, static_cast<size_t>(length));
  }
  return array;
}

Text mero_copy_text(const char *data, int64_t length) {
  return copyText({data, static_cast<size_t>(length)});
}

Text mero_read_file_text(const char *path, int64_t length) {
  clearFailure();
  int descriptor = openPath(PathText(path, length), OpenMode::Read);
  if (descriptor == -1) {
    return {"", 0};
  }
  Contents contents = readContents(descriptor, [](size_t size) -> char * {
    if (size == 0) {
      return nullptr;
    }
    return allocateText(static_cast<int64_t>(size), librarySite());
  });
  closeFile(descriptor);
  if (contents.length == 0) {
    return {"", 0};
  }
  return {contents.data, static_cast<int64_t>(contents.length)};
}

Array *mero_read_file_bytes(const char *path, int64_t length) {
  clearFailure();
  Array *array = nullptr;
  int descriptor = openPath(PathText(path, length), OpenMode::Read);
  if (descriptor != -1) {
    readContents(descriptor, [&](size_t size) {
      array = createArray(static_cast<int64_t>(size), 1, false, librarySite());
      return array->data;
    });
    closeFile(descriptor);
  }
  if (array == nullptr) {
    array = createArray(0, 1, false, librarySite());
  }
  return array;
}

void mero_write_file_text(const char *path, int64_t length, const char *data, int64_t size, int32_t mode) {
  clearFailure();
  OpenMode opened = OpenMode::Write;
  if (mode == 1) {
    opened = OpenMode::Append;
  }
  int descriptor = openPath(PathText(path, length), opened);
  if (descriptor == -1) {
    return;
  }
  writeAll(descriptor, data, static_cast<size_t>(size));
  if (closeFile(descriptor) == -1 && failure == 0 && errno != EINTR) {
    failure = errno;
  }
}

void mero_write_file_bytes(const char *path, int64_t length, const char *data, int64_t size, int32_t mode) {
  mero_write_file_text(path, length, data, size, mode);
}

int32_t mero_load_details(const char *path, int64_t length, int32_t followsLinks) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return 0;
  }
  if (!describePath(text.c_str(), followsLinks != 0, details)) {
    failure = errno;
    return 0;
  }
  return 1;
}

int32_t mero_detail_kind() {
  return details.kind;
}

double mero_detail_size() {
  return static_cast<double>(details.size);
}

double mero_detail_modified() {
  return details.modified;
}

int32_t mero_detail_mode() {
  return details.mode;
}

void mero_create_directory(const char *path, int64_t length, int32_t withParents) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return;
  }
  if (withParents == 0) {
    if (!createFolder(text.c_str())) {
      failure = errno;
    }
    return;
  }
  for (size_t end = 1; end <= text.text.size(); end++) {
    if (end < text.text.size() && text.text[end] != '/') {
      continue;
    }
    std::string part = text.text.substr(0, end);
    if (createFolder(part.c_str())) {
      continue;
    }
    int problem = errno;
    FileDetails found;
    if (!describePath(part.c_str(), true, found)) {
      failure = problem;
      return;
    }
    if (found.kind != 'd') {
      failure = ENOTDIR;
      if (end == text.text.size()) {
        failure = EEXIST;
      }
      return;
    }
  }
}

Text mero_list_entries(const char *path, int64_t length) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return {"", 0};
  }
  std::vector<std::pair<std::string, char>> names;
  if (!listFolder(text.c_str(), names)) {
    failure = errno;
    return {"", 0};
  }
  std::sort(names.begin(), names.end());
  std::string all;
  for (const auto &[name, kind] : names) {
    if (!all.empty()) {
      all += '\0';
    }
    all += kind;
    all += name;
  }
  return copyText(all);
}

void mero_remove_path(const char *path, int64_t length, int32_t isDirectory) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return;
  }
  bool isRemoved = false;
  if (isDirectory != 0) {
    isRemoved = removeFolder(text.c_str());
  } else {
    isRemoved = removeFile(text.c_str());
  }
  if (!isRemoved) {
    failure = errno;
  }
}

void mero_remove_tree(const char *path, int64_t length) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return;
  }
  FileDetails found;
  bool exists = describePath(text.c_str(), false, found);
  if ((exists && !removeTree(text.c_str())) || (!exists && errno != ENOENT)) {
    failure = errno;
  }
}

void mero_rename_path(const char *from, int64_t fromLength, const char *to, int64_t toLength) {
  clearFailure();
  PathText source(from, fromLength);
  PathText target(to, toLength);
  if (source.isValid && target.isValid && !renamePath(source.c_str(), target.c_str())) {
    failure = errno;
  }
}

void mero_copy_path(const char *from, int64_t fromLength, const char *to, int64_t toLength) {
  clearFailure();
  PathText source(from, fromLength);
  PathText target(to, toLength);
  int input = openPath(source, OpenMode::Read);
  if (input == -1) {
    return;
  }
  FileDetails found;
  FileDetails existing;
  if (!describeFile(input, found)) {
    failure = errno;
  } else if (found.kind == 'd') {
    failure = EISDIR;
  } else if (target.isValid && describePath(target.c_str(), true, existing) && existing.device == found.device &&
             existing.number == found.number) {
    failure = EINVAL;
  }
  int output = -1;
  if (failure == 0) {
    output = openPath(target, OpenMode::Write);
  }
  if (output != -1) {
    if (!copyContents(input, output)) {
      failure = errno;
    }
    if (failure == 0) {
      changeFileMode(output, found.mode & 0777);
    }
    if (closeFile(output) == -1 && failure == 0) {
      failure = errno;
    }
  }
  closeFile(input);
}

void mero_create_link(const char *target, int64_t targetLength, const char *path, int64_t length) {
  clearFailure();
  PathText destination(target, targetLength);
  PathText text(path, length);
  if (destination.isValid && text.isValid && !createLink(destination.c_str(), text.c_str())) {
    failure = errno;
  }
}

Text mero_read_link_text(const char *path, int64_t length) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return {"", 0};
  }
  std::string target;
  if (!readLinkTarget(text.c_str(), target)) {
    failure = errno;
    return {"", 0};
  }
  return copyText(target);
}

Text mero_find_real_path(const char *path, int64_t length) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return {"", 0};
  }
  std::string found;
  if (!findRealPath(text.c_str(), found)) {
    failure = errno;
    return {"", 0};
  }
  return copyText(found);
}

Text mero_find_temporary_directory() {
  std::string result = temporaryFolder();
  while (result.size() > 1 && result.back() == '/') {
    result.pop_back();
  }
  return copyText(result);
}

Text mero_create_temporary_directory(const char *prefix, int64_t length) {
  clearFailure();
  PathText pattern(prefix, length);
  if (!pattern.isValid) {
    return {"", 0};
  }
  pattern.text += "XXXXXX";
  if (!createTemporaryFolder(pattern.text)) {
    failure = errno;
    return {"", 0};
  }
  return copyText(pattern.text);
}

void mero_change_mode(const char *path, int64_t length, int32_t mode) {
  clearFailure();
  PathText text(path, length);
  if (text.isValid && !changePathMode(text.c_str(), mode)) {
    failure = errno;
  }
}

uint64_t mero_create_input(int32_t descriptor) {
  return reinterpret_cast<uintptr_t>(new Input{descriptor});
}

uint64_t mero_open_input(const char *path, int64_t length) {
  clearFailure();
  int descriptor = openPath(PathText(path, length), OpenMode::Read);
  if (descriptor == -1) {
    return 0;
  }
  FileDetails found;
  if (describeFile(descriptor, found) && found.kind == 'd') {
    failure = EISDIR;
    closeFile(descriptor);
    return 0;
  }
  return mero_create_input(descriptor);
}

int32_t mero_next_input_line(uint64_t handle) {
  clearFailure();
  Input &input = *reinterpret_cast<Input *>(static_cast<uintptr_t>(handle));
  reclaimText(input.line);
  input.line = {"", 0};
  size_t searched = 0;
  while (true) {
    size_t available = input.end - input.start;
    const char *start = input.buffer + input.start;
    const void *found = nullptr;
    if (available > searched) {
      found = std::memchr(start + searched, '\n', available - searched);
    }
    if (found != nullptr || (available > 0 && input.isEnded)) {
      size_t length = available;
      if (found != nullptr) {
        length = static_cast<size_t>(static_cast<const char *>(found) - start);
      }
      input.start += std::min(length + 1, available);
      if (found != nullptr && length > 0 && start[length - 1] == '\r') {
        length--;
      }
      if (length > static_cast<size_t>(maximumLength)) {
        failure = EFBIG;
        return 0;
      }
      input.line = lendText(start, static_cast<int64_t>(length));
      return 1;
    }
    searched = available;
    if (!fill(input) && (failure != 0 || input.end == input.start)) {
      return 0;
    }
  }
}

Text mero_input_line(uint64_t handle) {
  const Input &input = *reinterpret_cast<Input *>(static_cast<uintptr_t>(handle));
  if (input.isPlain) {
    return input.line;
  }
  return packText(input.line);
}

double mero_read_input(uint64_t handle, char *data, int64_t length) {
  clearFailure();
  Input &input = *reinterpret_cast<Input *>(static_cast<uintptr_t>(handle));
  if (length == 0) {
    return 0;
  }
  if (input.start == input.end && !fill(input)) {
    return 0;
  }
  size_t count = std::min(static_cast<size_t>(length), input.end - input.start);
  std::memcpy(data, input.buffer + input.start, count);
  input.start += count;
  return static_cast<double>(count);
}

Text mero_read_input_rest(uint64_t handle) {
  clearFailure();
  Input &input = *reinterpret_cast<Input *>(static_cast<uintptr_t>(handle));
  while (fill(input)) {
    if (input.end - input.start > static_cast<size_t>(maximumLength)) {
      failure = EFBIG;
    }
    if (failure != 0) {
      return {"", 0};
    }
  }
  if (failure != 0 || input.start == input.end) {
    return {"", 0};
  }
  Text result = copyText({input.buffer + input.start, input.end - input.start});
  input.start = input.end;
  return result;
}

void mero_seek_input(uint64_t handle, double position) {
  clearFailure();
  Input &input = *reinterpret_cast<Input *>(static_cast<uintptr_t>(handle));
  if (!seekFile(input.descriptor, static_cast<int64_t>(position))) {
    failure = errno;
    return;
  }
  input.start = 0;
  input.end = 0;
  input.isEnded = false;
}

int32_t mero_input_terminal(uint64_t handle) {
  return isTerminal(reinterpret_cast<Input *>(static_cast<uintptr_t>(handle))->descriptor);
}

void mero_close_input(uint64_t handle) {
  auto *input = reinterpret_cast<Input *>(static_cast<uintptr_t>(handle));
  reclaimText(input->line);
  if (input->descriptor > 2) {
    closeFile(input->descriptor);
  }
  std::free(input->buffer);
  delete input;
}

uint64_t mero_create_output(int32_t descriptor) {
  clearFailure();
  auto *output = new Output();
  output->descriptor = descriptor;
  if (descriptor == 1) {
    output->stream = stdout;
  } else if (descriptor == 2) {
    output->stream = stderr;
  } else {
    static const int registered = std::atexit(flushOutputs);
    static_cast<void>(registered);
    flushFiles = flushOutputs;
    FileDetails found;
    output->isPipe = describeFile(descriptor, found) && found.isPipe;
    output->buffer = std::make_unique_for_overwrite<char[]>(outputCapacity);
    std::lock_guard<Lock> lock(outputGuard);
    output->next = openOutputs;
    if (openOutputs != nullptr) {
      openOutputs->previous = output;
    }
    openOutputs = output;
  }
  return reinterpret_cast<uintptr_t>(output);
}

uint64_t mero_open_output(const char *path, int64_t length, int32_t appends) {
  clearFailure();
  OpenMode mode = OpenMode::Write;
  if (appends != 0) {
    mode = OpenMode::Append;
  }
  int descriptor = openPath(PathText(path, length), mode);
  if (descriptor == -1) {
    return 0;
  }
  return mero_create_output(descriptor);
}

void mero_write_output(uint64_t handle, const char *data, int64_t length) {
  clearFailure();
  putBytes(outputOf(handle), data, static_cast<size_t>(length));
}

void mero_write_output_line(uint64_t handle, const char *data, int64_t length) {
  clearFailure();
  Output &output = outputOf(handle);
  if (putBytes(output, data, static_cast<size_t>(length))) {
    putBytes(output, "\n", 1);
  }
}

void mero_write_output_bytes(uint64_t handle, const char *data, int64_t length) {
  mero_write_output(handle, data, length);
}

void mero_flush_output(uint64_t handle) {
  clearFailure();
  flushOutput(outputOf(handle));
}

int32_t mero_output_terminal(uint64_t handle) {
  return isTerminal(outputOf(handle).descriptor);
}

double mero_output_columns(uint64_t handle) {
  return terminalColumns(outputOf(handle).descriptor);
}

void mero_close_output(uint64_t handle) {
  clearFailure();
  Output *output = &outputOf(handle);
  flushOutput(*output);
  if (output->stream == nullptr) {
    if (closeFile(output->descriptor) != 0 && failure == 0) {
      failure = errno;
    }
    std::lock_guard<Lock> lock(outputGuard);
    if (output->previous != nullptr) {
      output->previous->next = output->next;
    } else {
      openOutputs = output->next;
    }
    if (output->next != nullptr) {
      output->next->previous = output->previous;
    }
  }
  delete output;
}

}

extern "C" int32_t mero_on_windows() {
  return isWindows();
}

extern "C" Text mero_normalize_path(const char *data, int64_t length) {
  std::string whole(data, static_cast<size_t>(length));
  std::string_view path = whole;
  std::string drive;
  if (isWindows()) {
    std::replace(whole.begin(), whole.end(), '\\', '/');
    if (path.size() >= 2 && path[1] == ':') {
      drive = whole.substr(0, 2);
      path.remove_prefix(2);
    } else if (path.starts_with("//")) {
      drive = "/";
    }
  }
  bool isAbsolute = path.starts_with('/');
  std::vector<std::string_view> parts;
  size_t start = 0;
  while (start <= path.size()) {
    size_t end = std::min(path.find('/', start), path.size());
    std::string_view part = path.substr(start, end - start);
    start = end + 1;
    if (part.empty() || part == ".") {
      continue;
    }
    if (part != "..") {
      parts.push_back(part);
    } else if (!parts.empty() && parts.back() != "..") {
      parts.pop_back();
    } else if (!isAbsolute) {
      parts.push_back(part);
    }
  }
  std::string result;
  for (std::string_view part : parts) {
    if (isAbsolute || !result.empty()) {
      result += '/';
    }
    result += part;
  }
  if (result.empty() && isAbsolute) {
    return copyText(drive + "/");
  }
  if (result.empty()) {
    result = ".";
  }
  if (path.ends_with('/')) {
    result += '/';
  }
  return copyText(drive + result);
}
