#ifndef _WIN32

#include "platform.hpp"

#include "memory.hpp"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <string_view>

#include <dirent.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __APPLE__
#include <copyfile.h>
#elif defined(__linux__)
#include <signal.h>
#endif

namespace trust {

namespace {

char kindOf(mode_t mode) {
  if (S_ISREG(mode)) {
    return 'f';
  }
  if (S_ISDIR(mode)) {
    return 'd';
  }
  if (S_ISLNK(mode)) {
    return 'l';
  }
  return 'o';
}

void copyDetails(const struct stat &found, FileDetails &details) {
#ifdef __APPLE__
  const timespec &time = found.st_mtimespec;
#else
  const timespec &time = found.st_mtim;
#endif
  details.device = static_cast<uint64_t>(found.st_dev);
  details.number = static_cast<uint64_t>(found.st_ino);
  details.size = found.st_size;
  details.modified = static_cast<double>(time.tv_sec) * 1000 + static_cast<double>(time.tv_nsec / 1000000);
  details.mode = found.st_mode & 07777;
  details.kind = kindOf(found.st_mode);
  details.isPipe = S_ISFIFO(found.st_mode);
}

bool removeTreeAt(int parent, const char *name) {
  if (unlinkat(parent, name, 0) == 0) {
    return true;
  }
  int problem = errno;
  int descriptor = openat(parent, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
  if (descriptor == -1) {
    if (errno == ENOTDIR || errno == ELOOP) {
      errno = problem;
    }
    return false;
  }
  DIR *directory = fdopendir(descriptor);
  if (directory == nullptr) {
    problem = errno;
    close(descriptor);
    errno = problem;
    return false;
  }
  std::vector<std::string> names;
  while (dirent *entry = readdir(directory)) {
    std::string_view found = entry->d_name;
    if (found != "." && found != "..") {
      names.emplace_back(found);
    }
  }
  for (const std::string &child : names) {
    if (!removeTreeAt(dirfd(directory), child.c_str())) {
      problem = errno;
      closedir(directory);
      errno = problem;
      return false;
    }
  }
  closedir(directory);
  return unlinkat(parent, name, AT_REMOVEDIR) == 0;
}

}

int openFile(const char *path, OpenMode mode) {
  int flags = O_RDONLY;
  if (mode == OpenMode::Write) {
    flags = O_WRONLY | O_CREAT | O_TRUNC;
  } else if (mode == OpenMode::Append) {
    flags = O_WRONLY | O_CREAT | O_APPEND;
  }
  return open(path, flags | O_CLOEXEC, 0666);
}

int64_t readFile(int descriptor, char *data, size_t size) {
  return read(descriptor, data, size);
}

int64_t writeFile(int descriptor, const char *data, size_t size) {
  return write(descriptor, data, size);
}

#ifdef __linux__

int64_t writeQuietly(int descriptor, const char *data, size_t size) {
  sigset_t broken;
  sigset_t previous;
  sigset_t waiting;
  sigemptyset(&broken);
  sigaddset(&broken, SIGPIPE);
  sigpending(&waiting);
  pthread_sigmask(SIG_BLOCK, &broken, &previous);
  ssize_t count = write(descriptor, data, size);
  int problem = errno;
  if (count == -1 && problem == EPIPE && sigismember(&waiting, SIGPIPE) == 0) {
    timespec now = {};
    while (sigtimedwait(&broken, nullptr, &now) == -1 && errno == EINTR) {
    }
  }
  pthread_sigmask(SIG_SETMASK, &previous, nullptr);
  errno = problem;
  return count;
}

#else

int64_t writeQuietly(int descriptor, const char *data, size_t size) {
  return write(descriptor, data, size);
}

#endif

int closeFile(int descriptor) {
  return close(descriptor);
}

bool seekFile(int descriptor, int64_t position) {
  return lseek(descriptor, static_cast<off_t>(position), SEEK_SET) != -1;
}

bool describeFile(int descriptor, FileDetails &details) {
  struct stat found = {};
  if (fstat(descriptor, &found) == -1) {
    return false;
  }
  copyDetails(found, details);
  return true;
}

bool describePath(const char *path, bool followsLinks, FileDetails &details) {
  struct stat found = {};
  int result = 0;
  if (followsLinks) {
    result = stat(path, &found);
  } else {
    result = lstat(path, &found);
  }
  if (result == -1) {
    return false;
  }
  copyDetails(found, details);
  return true;
}

bool createFolder(const char *path) {
  return mkdir(path, 0777) == 0;
}

bool removeFolder(const char *path) {
  return rmdir(path) == 0;
}

bool removeFile(const char *path) {
  return unlink(path) == 0;
}

bool removeTree(const char *path) {
  return removeTreeAt(AT_FDCWD, path);
}

bool listFolder(const char *path, std::vector<std::pair<std::string, char>> &names) {
  DIR *directory = opendir(path);
  if (directory == nullptr) {
    return false;
  }
  int problem = 0;
  while (true) {
    errno = 0;
    dirent *entry = readdir(directory);
    if (entry == nullptr) {
      problem = errno;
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
        kind = kindOf(found.st_mode);
      }
    }
    names.emplace_back(name, kind);
  }
  closedir(directory);
  errno = problem;
  return problem == 0;
}

bool renamePath(const char *from, const char *to) {
  return rename(from, to) == 0;
}

bool copyContents(int input, int output) {
#ifdef __APPLE__
  return fcopyfile(input, output, nullptr, COPYFILE_DATA) != -1;
#else
  std::vector<char> buffer(65536);
  while (true) {
    ssize_t count = read(input, buffer.data(), buffer.size());
    if (count == 0) {
      return true;
    }
    if (count == -1 && errno != EINTR) {
      return false;
    }
    ssize_t written = 0;
    while (written < count) {
      ssize_t part = write(output, buffer.data() + written, static_cast<size_t>(count - written));
      if (part >= 0) {
        written += part;
      } else if (errno != EINTR) {
        return false;
      }
    }
  }
#endif
}

bool changeFileMode([[maybe_unused]] int descriptor, [[maybe_unused]] int32_t mode) {
#ifdef __wasm__
  return true;
#else
  return fchmod(descriptor, static_cast<mode_t>(mode)) == 0;
#endif
}

bool changePathMode(const char *path, int32_t mode) {
  return chmod(path, static_cast<mode_t>(mode)) == 0;
}

bool createLink(const char *target, const char *path) {
  return symlink(target, path) == 0;
}

bool readLinkTarget(const char *path, std::string &target) {
  char buffer[PATH_MAX];
  ssize_t count = readlink(path, buffer, sizeof(buffer));
  if (count == -1) {
    return false;
  }
  target.assign(buffer, static_cast<size_t>(count));
  return true;
}

bool findRealPath(const char *path, std::string &found) {
  char *result = realpath(path, nullptr);
  if (result == nullptr) {
    return false;
  }
  found = result;
  std::free(result);
  return true;
}

bool createTemporaryFolder(std::string &pattern) {
#ifdef __wasi__
  return mkdir(pattern.c_str(), 0700) == 0;
#else
  return mkdtemp(pattern.data()) != nullptr;
#endif
}

std::string temporaryFolder() {
  const char *folder = std::getenv("TMPDIR");
  if (folder != nullptr && folder[0] != '\0') {
    return folder;
  }
  return "/tmp";
}

bool isTerminal(int descriptor) {
  return isatty(descriptor) != 0;
}

int terminalColumns([[maybe_unused]] int descriptor) {
#ifdef __wasi__
  return 0;
#else
  winsize size = {};
  if (ioctl(descriptor, TIOCGWINSZ, &size) == -1) {
    return 0;
  }
  return size.ws_col;
#endif
}

bool isWindows() {
  return false;
}

}

#endif
