#include "system.hpp"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include <dirent.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef __wasm__
#include <copyfile.h>
#endif

namespace trust {

namespace {

thread_local int failure = 0;
thread_local std::string failureDetail;

struct FailureName {
  int code;
  const char *name;
};

const FailureName failureNames[] = {
    {EPERM, "EPERM"},         {ENOENT, "ENOENT"},       {ESRCH, "ESRCH"},     {EINTR, "EINTR"},
    {EIO, "EIO"},             {ENXIO, "ENXIO"},         {E2BIG, "E2BIG"},     {ENOEXEC, "ENOEXEC"},
    {EBADF, "EBADF"},         {ECHILD, "ECHILD"},       {ENOMEM, "ENOMEM"},   {EACCES, "EACCES"},
    {EBUSY, "EBUSY"},         {EEXIST, "EEXIST"},       {EXDEV, "EXDEV"},     {ENOTDIR, "ENOTDIR"},
    {EISDIR, "EISDIR"},       {EINVAL, "EINVAL"},       {EMFILE, "EMFILE"},   {ENFILE, "ENFILE"},
    {ENOTTY, "ENOTTY"},       {EFBIG, "EFBIG"},         {ENOSPC, "ENOSPC"},   {ESPIPE, "ESPIPE"},
    {EROFS, "EROFS"},         {EMLINK, "EMLINK"},       {EPIPE, "EPIPE"},     {EAGAIN, "EAGAIN"},
    {ENOTSUP, "ENOTSUP"},     {ENAMETOOLONG, "ENAMETOOLONG"}, {ENOTEMPTY, "ENOTEMPTY"}, {ELOOP, "ELOOP"},
    {ETXTBSY, "ETXTBSY"},     {EDQUOT, "EDQUOT"},       {EOVERFLOW, "EOVERFLOW"}, {ENOSYS, "ENOSYS"},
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

int openPath(const PathText &path, int flags) {
  if (!path.isValid) {
    return -1;
  }
  while (true) {
    int descriptor = open(path.c_str(), flags | O_CLOEXEC, 0666);
    if (descriptor != -1) {
      return descriptor;
    }
    if (errno != EINTR || isInterrupted()) {
      failure = errno;
      return -1;
    }
  }
}

ssize_t readSome(int descriptor, char *data, size_t size) {
  while (true) {
    if (!awaitReadable(descriptor)) {
      failure = EINTR;
      return -1;
    }
    ssize_t count = read(descriptor, data, std::min(size, size_t(1) << 30));
    if (count >= 0) {
      return count;
    }
    if (errno != EINTR || isInterrupted()) {
      failure = errno;
      return -1;
    }
  }
}

bool writeAll(int descriptor, const char *data, size_t size) {
  while (size > 0) {
    ssize_t count = write(descriptor, data, std::min(size, size_t(1) << 30));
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
  struct stat details = {};
  if (fstat(descriptor, &details) == -1) {
    failure = errno;
    return {};
  }
  if (S_ISDIR(details.st_mode)) {
    failure = EISDIR;
    return {};
  }
  size_t expected = 0;
  if (S_ISREG(details.st_mode) && details.st_size > 0) {
    expected = static_cast<size_t>(details.st_size);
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
    ssize_t count = readSome(descriptor, buffer + length, capacity - length);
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
  Text line = {"", 0};
};

bool fill(Input &input) {
  if (input.isEnded) {
    return false;
  }
  if (input.descriptor == STDIN_FILENO) {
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
  ssize_t count = readSome(input.descriptor, input.buffer + input.end, input.capacity - input.end);
  if (count <= 0) {
    input.isEnded = count == 0;
    return false;
  }
  input.end += static_cast<size_t>(count);
  return true;
}

constexpr size_t outputCapacity = 65536;

struct Output {
  FILE *stream = nullptr;
  int descriptor = -1;
  size_t length = 0;
  std::unique_ptr<char[]> buffer;
  Output *previous = nullptr;
  Output *next = nullptr;
};

Output *openOutputs = nullptr;
std::mutex outputGuard;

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
  return writeAll(output.descriptor, output.buffer.get(), std::exchange(output.length, 0));
}

void flushOutputs() {
  std::lock_guard<std::mutex> lock(outputGuard);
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
      return writeAll(output.descriptor, data, size);
    }
  }
  std::memcpy(output.buffer.get() + output.length, data, size);
  output.length += size;
  return true;
}

struct stat details;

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

using namespace trust;

extern "C" {

int32_t trust_has_failed() {
  if (failure != 0) {
    return 1;
  }
  return 0;
}

int32_t trust_take_failure() {
  int result = failure;
  failure = 0;
  return result;
}

Text trust_failure_code(int32_t code) {
  for (const FailureName &entry : failureNames) {
    if (entry.code == code) {
      return staticText(entry.name);
    }
  }
  return staticText("EUNKNOWN");
}

Text trust_failure_text(int32_t code) {
  if (!failureDetail.empty()) {
    return copyText(std::exchange(failureDetail, ""));
  }
  return copyText(std::strerror(code));
}

Text trust_copy_text(const char *data, int64_t length) {
  return copyText({data, static_cast<size_t>(length)});
}

Text trust_read_file_text(const char *path, int64_t length) {
  clearFailure();
  int descriptor = openPath(PathText(path, length), O_RDONLY);
  if (descriptor == -1) {
    return {"", 0};
  }
  Contents contents = readContents(descriptor, [](size_t size) -> char * {
    if (size == 0) {
      return nullptr;
    }
    return allocateText(static_cast<int64_t>(size), librarySite());
  });
  close(descriptor);
  if (contents.length == 0) {
    return {"", 0};
  }
  return {contents.data, static_cast<int64_t>(contents.length)};
}

Array *trust_read_file_bytes(const char *path, int64_t length) {
  clearFailure();
  Array *array = nullptr;
  int descriptor = openPath(PathText(path, length), O_RDONLY);
  if (descriptor != -1) {
    readContents(descriptor, [&](size_t size) {
      array = createArray(static_cast<int64_t>(size), 1, false, librarySite());
      return array->data;
    });
    close(descriptor);
  }
  if (array == nullptr) {
    array = createArray(0, 1, false, librarySite());
  }
  return array;
}

void trust_write_file_text(const char *path, int64_t length, const char *data, int64_t size, int32_t mode) {
  clearFailure();
  int flags = O_WRONLY | O_CREAT | O_TRUNC;
  if (mode == 1) {
    flags = O_WRONLY | O_CREAT | O_APPEND;
  }
  int descriptor = openPath(PathText(path, length), flags);
  if (descriptor == -1) {
    return;
  }
  writeAll(descriptor, data, static_cast<size_t>(size));
  if (close(descriptor) == -1 && failure == 0 && errno != EINTR) {
    failure = errno;
  }
}

void trust_write_file_bytes(const char *path, int64_t length, const char *data, int64_t size, int32_t mode) {
  trust_write_file_text(path, length, data, size, mode);
}

int32_t trust_load_details(const char *path, int64_t length, int32_t followsLinks) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return 0;
  }
  int result = 0;
  if (followsLinks != 0) {
    result = stat(text.c_str(), &details);
  } else {
    result = lstat(text.c_str(), &details);
  }
  if (result == -1) {
    failure = errno;
    return 0;
  }
  return 1;
}

int32_t trust_detail_kind() {
  if (S_ISREG(details.st_mode)) {
    return 'f';
  }
  if (S_ISDIR(details.st_mode)) {
    return 'd';
  }
  if (S_ISLNK(details.st_mode)) {
    return 'l';
  }
  return 'o';
}

double trust_detail_size() {
  return static_cast<double>(details.st_size);
}

double trust_detail_modified() {
#ifdef __wasm__
  const timespec &time = details.st_mtim;
#else
  const timespec &time = details.st_mtimespec;
#endif
  return static_cast<double>(time.tv_sec) * 1000 + static_cast<double>(time.tv_nsec / 1000000);
}

int32_t trust_detail_mode() {
  return details.st_mode & 07777;
}

void trust_create_directory(const char *path, int64_t length, int32_t withParents) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return;
  }
  if (withParents == 0) {
    if (mkdir(text.c_str(), 0777) == -1) {
      failure = errno;
    }
    return;
  }
  for (size_t end = 1; end <= text.text.size(); end++) {
    if (end < text.text.size() && text.text[end] != '/') {
      continue;
    }
    std::string part = text.text.substr(0, end);
    if (mkdir(part.c_str(), 0777) == 0) {
      continue;
    }
    int problem = errno;
    struct stat found = {};
    if (stat(part.c_str(), &found) == -1) {
      failure = problem;
      return;
    }
    if (!S_ISDIR(found.st_mode)) {
      failure = ENOTDIR;
      if (end == text.text.size()) {
        failure = EEXIST;
      }
      return;
    }
  }
}

Text trust_list_entries(const char *path, int64_t length) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return {"", 0};
  }
  DIR *directory = opendir(text.c_str());
  if (directory == nullptr) {
    failure = errno;
    return {"", 0};
  }
  std::vector<std::pair<std::string, char>> names;
  while (true) {
    errno = 0;
    dirent *entry = readdir(directory);
    if (entry == nullptr) {
      failure = errno;
      break;
    }
    std::string_view name = entry->d_name;
    if (name == "." || name == "..") {
      continue;
    }
    char kind = 'o';
    if (entry->d_type == DT_REG) {
      kind = 'f';
    } else if (entry->d_type == DT_DIR) {
      kind = 'd';
    } else if (entry->d_type == DT_LNK) {
      kind = 'l';
    } else if (entry->d_type == DT_UNKNOWN) {
      struct stat found = {};
      if (fstatat(dirfd(directory), entry->d_name, &found, AT_SYMLINK_NOFOLLOW) == 0) {
        if (S_ISREG(found.st_mode)) {
          kind = 'f';
        } else if (S_ISDIR(found.st_mode)) {
          kind = 'd';
        } else if (S_ISLNK(found.st_mode)) {
          kind = 'l';
        }
      }
    }
    names.emplace_back(name, kind);
  }
  closedir(directory);
  if (failure != 0) {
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

void trust_remove_path(const char *path, int64_t length, int32_t isDirectory) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return;
  }
  int result = 0;
  if (isDirectory != 0) {
    result = rmdir(text.c_str());
  } else {
    result = unlink(text.c_str());
  }
  if (result == -1) {
    failure = errno;
  }
}

}

namespace {

void removeTree(int parent, const char *name) {
  int problem = 0;
  if (unlinkat(parent, name, 0) == 0) {
    return;
  }
  problem = errno;
  int descriptor = openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (descriptor == -1) {
    failure = problem;
    if (errno != ENOTDIR && errno != ELOOP) {
      failure = errno;
    }
    return;
  }
  DIR *directory = fdopendir(descriptor);
  if (directory == nullptr) {
    failure = errno;
    close(descriptor);
    return;
  }
  std::vector<std::string> names;
  while (dirent *entry = readdir(directory)) {
    std::string_view found = entry->d_name;
    if (found != "." && found != "..") {
      names.emplace_back(found);
    }
  }
  for (const std::string &child : names) {
    if (failure == 0) {
      removeTree(dirfd(directory), child.c_str());
    }
  }
  closedir(directory);
  if (failure == 0 && unlinkat(parent, name, AT_REMOVEDIR) == -1) {
    failure = errno;
  }
}

}

extern "C" {

void trust_remove_tree(const char *path, int64_t length) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return;
  }
  struct stat found = {};
  if (lstat(text.c_str(), &found) == -1) {
    if (errno != ENOENT) {
      failure = errno;
    }
    return;
  }
  removeTree(AT_FDCWD, text.c_str());
}

void trust_rename_path(const char *from, int64_t fromLength, const char *to, int64_t toLength) {
  clearFailure();
  PathText source(from, fromLength);
  PathText target(to, toLength);
  if (source.isValid && target.isValid && rename(source.c_str(), target.c_str()) == -1) {
    failure = errno;
  }
}

void trust_copy_path(const char *from, int64_t fromLength, const char *to, int64_t toLength) {
  clearFailure();
  PathText source(from, fromLength);
  PathText target(to, toLength);
  int input = openPath(source, O_RDONLY);
  if (input == -1) {
    return;
  }
  struct stat found = {};
  struct stat existing = {};
  if (fstat(input, &found) == -1) {
    failure = errno;
  } else if (S_ISDIR(found.st_mode)) {
    failure = EISDIR;
  } else if (target.isValid && stat(target.c_str(), &existing) == 0 && existing.st_dev == found.st_dev &&
             existing.st_ino == found.st_ino) {
    failure = EINVAL;
  }
  int output = -1;
  if (failure == 0) {
    output = openPath(target, O_WRONLY | O_CREAT | O_TRUNC);
  }
  if (output != -1) {
#ifndef __wasm__
    if (fcopyfile(input, output, nullptr, COPYFILE_DATA) == -1) {
      failure = errno;
    }
    if (failure == 0) {
      fchmod(output, found.st_mode & 0777);
    }
#else
    std::vector<char> buffer(65536);
    while (failure == 0) {
      ssize_t count = readSome(input, buffer.data(), buffer.size());
      if (count <= 0 || !writeAll(output, buffer.data(), static_cast<size_t>(count))) {
        break;
      }
    }
#endif
    if (close(output) == -1 && failure == 0) {
      failure = errno;
    }
  }
  close(input);
}

void trust_create_link(const char *target, int64_t targetLength, const char *path, int64_t length) {
  clearFailure();
  PathText destination(target, targetLength);
  PathText text(path, length);
  if (destination.isValid && text.isValid && symlink(destination.c_str(), text.c_str()) == -1) {
    failure = errno;
  }
}

Text trust_read_link_text(const char *path, int64_t length) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return {"", 0};
  }
  char buffer[PATH_MAX];
  ssize_t count = readlink(text.c_str(), buffer, sizeof(buffer));
  if (count == -1) {
    failure = errno;
    return {"", 0};
  }
  return copyText({buffer, static_cast<size_t>(count)});
}

Text trust_find_real_path(const char *path, int64_t length) {
  clearFailure();
  PathText text(path, length);
  if (!text.isValid) {
    return {"", 0};
  }
  char *found = realpath(text.c_str(), nullptr);
  if (found == nullptr) {
    failure = errno;
    return {"", 0};
  }
  Text result = copyText(found);
  std::free(found);
  return result;
}

Text trust_find_temporary_directory() {
  std::string result = "/tmp";
  const char *folder = std::getenv("TMPDIR");
  if (folder != nullptr && folder[0] != '\0') {
    result = folder;
  }
  while (result.size() > 1 && result.back() == '/') {
    result.pop_back();
  }
  return copyText(result);
}

Text trust_create_temporary_directory(const char *prefix, int64_t length) {
  clearFailure();
  PathText pattern(prefix, length);
  if (!pattern.isValid) {
    return {"", 0};
  }
  pattern.text += "XXXXXX";
  if (mkdtemp(pattern.text.data()) == nullptr) {
    failure = errno;
    return {"", 0};
  }
  return copyText(pattern.text);
}

void trust_change_mode(const char *path, int64_t length, int32_t mode) {
  clearFailure();
  PathText text(path, length);
  if (text.isValid && chmod(text.c_str(), static_cast<mode_t>(mode)) == -1) {
    failure = errno;
  }
}

uint64_t trust_create_input(int32_t descriptor) {
  return reinterpret_cast<uintptr_t>(new Input{descriptor});
}

uint64_t trust_open_input(const char *path, int64_t length) {
  clearFailure();
  int descriptor = openPath(PathText(path, length), O_RDONLY);
  if (descriptor == -1) {
    return 0;
  }
  struct stat found = {};
  if (fstat(descriptor, &found) == 0 && S_ISDIR(found.st_mode)) {
    failure = EISDIR;
    close(descriptor);
    return 0;
  }
  return trust_create_input(descriptor);
}

int32_t trust_next_input_line(uint64_t handle) {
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

Text trust_input_line(uint64_t handle) {
  return reinterpret_cast<Input *>(static_cast<uintptr_t>(handle))->line;
}

double trust_read_input(uint64_t handle, char *data, int64_t length) {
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

Text trust_read_input_rest(uint64_t handle) {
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

void trust_seek_input(uint64_t handle, double position) {
  clearFailure();
  Input &input = *reinterpret_cast<Input *>(static_cast<uintptr_t>(handle));
  if (lseek(input.descriptor, static_cast<off_t>(position), SEEK_SET) == -1) {
    failure = errno;
    return;
  }
  input.start = 0;
  input.end = 0;
  input.isEnded = false;
}

int32_t trust_input_terminal(uint64_t handle) {
  return isatty(reinterpret_cast<Input *>(static_cast<uintptr_t>(handle))->descriptor);
}

void trust_close_input(uint64_t handle) {
  auto *input = reinterpret_cast<Input *>(static_cast<uintptr_t>(handle));
  reclaimText(input->line);
  if (input->descriptor > STDERR_FILENO) {
    close(input->descriptor);
  }
  std::free(input->buffer);
  delete input;
}

uint64_t trust_create_output(int32_t descriptor) {
  clearFailure();
  auto *output = new Output();
  output->descriptor = descriptor;
  if (descriptor == STDOUT_FILENO) {
    output->stream = stdout;
  } else if (descriptor == STDERR_FILENO) {
    output->stream = stderr;
  } else {
    static const int registered = std::atexit(flushOutputs);
    static_cast<void>(registered);
    flushFiles = flushOutputs;
    output->buffer = std::make_unique_for_overwrite<char[]>(outputCapacity);
    std::lock_guard<std::mutex> lock(outputGuard);
    output->next = openOutputs;
    if (openOutputs != nullptr) {
      openOutputs->previous = output;
    }
    openOutputs = output;
  }
  return reinterpret_cast<uintptr_t>(output);
}

uint64_t trust_open_output(const char *path, int64_t length, int32_t appends) {
  clearFailure();
  int flags = O_WRONLY | O_CREAT | O_TRUNC;
  if (appends != 0) {
    flags = O_WRONLY | O_CREAT | O_APPEND;
  }
  int descriptor = openPath(PathText(path, length), flags);
  if (descriptor == -1) {
    return 0;
  }
  return trust_create_output(descriptor);
}

void trust_write_output(uint64_t handle, const char *data, int64_t length) {
  clearFailure();
  putBytes(outputOf(handle), data, static_cast<size_t>(length));
}

void trust_write_output_line(uint64_t handle, const char *data, int64_t length) {
  clearFailure();
  Output &output = outputOf(handle);
  if (putBytes(output, data, static_cast<size_t>(length))) {
    putBytes(output, "\n", 1);
  }
}

void trust_write_output_bytes(uint64_t handle, const char *data, int64_t length) {
  trust_write_output(handle, data, length);
}

void trust_flush_output(uint64_t handle) {
  clearFailure();
  flushOutput(outputOf(handle));
}

int32_t trust_output_terminal(uint64_t handle) {
  return isatty(outputOf(handle).descriptor);
}

double trust_output_columns(uint64_t handle) {
  winsize size = {};
  if (ioctl(outputOf(handle).descriptor, TIOCGWINSZ, &size) == -1) {
    return 0;
  }
  return size.ws_col;
}

void trust_close_output(uint64_t handle) {
  clearFailure();
  Output *output = &outputOf(handle);
  flushOutput(*output);
  if (output->stream == nullptr) {
    if (close(output->descriptor) != 0 && failure == 0) {
      failure = errno;
    }
    std::lock_guard<std::mutex> lock(outputGuard);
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

extern "C" Text trust_normalize_path(const char *data, int64_t length) {
  std::string_view path(data, static_cast<size_t>(length));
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
    return copyText("/");
  }
  if (result.empty()) {
    result = ".";
  }
  if (path.ends_with('/')) {
    result += '/';
  }
  return copyText(result);
}
