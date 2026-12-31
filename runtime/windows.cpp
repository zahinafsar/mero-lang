#ifdef _WIN32

#include "windows.hpp"

#include "platform.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include <bcrypt.h>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#include <winioctl.h>

namespace trust {

std::wstring wideText(std::string_view text) {
  if (text.empty()) {
    return {};
  }
  int size = static_cast<int>(text.size());
  int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0);
  std::wstring result(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(), length);
  return result;
}

std::string plainText(std::wstring_view text) {
  if (text.empty()) {
    return {};
  }
  int size = static_cast<int>(text.size());
  int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), size, nullptr, 0, nullptr, nullptr);
  std::string result(static_cast<size_t>(length), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), size, result.data(), length, nullptr, nullptr);
  return result;
}

std::string plainPath(std::wstring_view text) {
  if (text.starts_with(L"\\\\?\\UNC\\")) {
    std::string result = "//" + plainText(text.substr(8));
    std::replace(result.begin(), result.end(), '\\', '/');
    return result;
  }
  if (text.starts_with(L"\\\\?\\")) {
    text.remove_prefix(4);
  }
  std::string result = plainText(text);
  std::replace(result.begin(), result.end(), '\\', '/');
  return result;
}

int errorCodeOf(DWORD problem) {
  switch (problem) {
  case ERROR_FILE_NOT_FOUND:
  case ERROR_PATH_NOT_FOUND:
  case ERROR_INVALID_DRIVE:
  case ERROR_BAD_NETPATH:
  case ERROR_BAD_NET_NAME:
  case ERROR_INVALID_NAME:
  case ERROR_BAD_PATHNAME:
    return ENOENT;
  case ERROR_ACCESS_DENIED:
  case ERROR_PRIVILEGE_NOT_HELD:
    return EACCES;
  case ERROR_SHARING_VIOLATION:
  case ERROR_LOCK_VIOLATION:
  case ERROR_BUSY:
    return EBUSY;
  case ERROR_FILE_EXISTS:
  case ERROR_ALREADY_EXISTS:
    return EEXIST;
  case ERROR_DIRECTORY:
    return ENOTDIR;
  case ERROR_DIR_NOT_EMPTY:
    return ENOTEMPTY;
  case ERROR_NOT_SAME_DEVICE:
    return EXDEV;
  case ERROR_WRITE_PROTECT:
    return EROFS;
  case ERROR_DISK_FULL:
  case ERROR_HANDLE_DISK_FULL:
    return ENOSPC;
  case ERROR_TOO_MANY_OPEN_FILES:
    return EMFILE;
  case ERROR_NOT_ENOUGH_MEMORY:
  case ERROR_OUTOFMEMORY:
    return ENOMEM;
  case ERROR_INVALID_HANDLE:
    return EBADF;
  case ERROR_BROKEN_PIPE:
  case ERROR_NO_DATA:
    return EPIPE;
  case ERROR_FILENAME_EXCED_RANGE:
    return ENAMETOOLONG;
  case ERROR_NOT_SUPPORTED:
  case ERROR_CALL_NOT_IMPLEMENTED:
    return ENOTSUP;
  case ERROR_BAD_EXE_FORMAT:
    return ENOEXEC;
  case ERROR_CANT_RESOLVE_FILENAME:
    return ELOOP;
  case ERROR_INVALID_PARAMETER:
  case ERROR_NOT_A_REPARSE_POINT:
    return EINVAL;
  default:
    return EIO;
  }
}

bool failWindows() {
  errno = errorCodeOf(GetLastError());
  return false;
}

bool failSocket() {
  int problem = WSAGetLastError();
  switch (problem) {
  case WSAEWOULDBLOCK:
    errno = EAGAIN;
    break;
  case WSAEINPROGRESS:
    errno = EINPROGRESS;
    break;
  case WSAEINTR:
    errno = EINTR;
    break;
  case WSAEACCES:
    errno = EACCES;
    break;
  case WSAEADDRINUSE:
    errno = EADDRINUSE;
    break;
  case WSAEADDRNOTAVAIL:
    errno = EADDRNOTAVAIL;
    break;
  case WSAEAFNOSUPPORT:
    errno = EAFNOSUPPORT;
    break;
  case WSAECONNABORTED:
    errno = ECONNABORTED;
    break;
  case WSAECONNREFUSED:
    errno = ECONNREFUSED;
    break;
  case WSAECONNRESET:
  case WSAENETRESET:
    errno = ECONNRESET;
    break;
  case WSAEHOSTUNREACH:
    errno = EHOSTUNREACH;
    break;
  case WSAENETUNREACH:
    errno = ENETUNREACH;
    break;
  case WSAENETDOWN:
    errno = ENETDOWN;
    break;
  case WSAENOBUFS:
    errno = ENOBUFS;
    break;
  case WSAENOTCONN:
    errno = ENOTCONN;
    break;
  case WSAESHUTDOWN:
    errno = EPIPE;
    break;
  case WSAETIMEDOUT:
    errno = ETIMEDOUT;
    break;
  case WSAEMSGSIZE:
    errno = EMSGSIZE;
    break;
  case WSAEMFILE:
    errno = EMFILE;
    break;
  case WSAEINVAL:
    errno = EINVAL;
    break;
  default:
    errno = EIO;
    break;
  }
  return false;
}

void startSockets() {
  static const int started = [] {
    WSADATA details;
    return WSAStartup(MAKEWORD(2, 2), &details);
  }();
  static_cast<void>(started);
}

void openConsole() {
  _setmode(0, _O_BINARY);
  _setmode(1, _O_BINARY);
  _setmode(2, _O_BINARY);
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);
  HANDLE console = GetStdHandle(STD_OUTPUT_HANDLE);
  DWORD mode = 0;
  if (GetConsoleMode(console, &mode) != 0) {
    SetConsoleMode(console, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
  }
}

namespace {

std::wstring widePath(const char *path) {
  std::wstring result = wideText(path);
  std::replace(result.begin(), result.end(), L'/', L'\\');
  if (result.size() < 248 || result.starts_with(L"\\\\?\\")) {
    return result;
  }
  DWORD length = GetFullPathNameW(result.c_str(), 0, nullptr, nullptr);
  std::wstring whole(length, L'\0');
  whole.resize(GetFullPathNameW(result.c_str(), length, whole.data(), nullptr));
  if (whole.starts_with(L"\\\\")) {
    return L"\\\\?\\UNC\\" + whole.substr(2);
  }
  return L"\\\\?\\" + whole;
}

HANDLE openHandle(const char *path, DWORD access, DWORD flags) {
  return CreateFileW(widePath(path).c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                     OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | flags, nullptr);
}

bool isLink(DWORD attributes, DWORD tag) {
  return (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
         (tag == IO_REPARSE_TAG_SYMLINK || tag == IO_REPARSE_TAG_MOUNT_POINT);
}

bool describeHandle(HANDLE handle, FileDetails &details) {
  DWORD kind = GetFileType(handle);
  details = FileDetails();
  if (kind != FILE_TYPE_DISK) {
    details.isPipe = kind == FILE_TYPE_PIPE;
    return true;
  }
  BY_HANDLE_FILE_INFORMATION found = {};
  FILE_ATTRIBUTE_TAG_INFO tag = {};
  if (GetFileInformationByHandle(handle, &found) == 0) {
    return failWindows();
  }
  GetFileInformationByHandleEx(handle, FileAttributeTagInfo, &tag, sizeof(tag));
  details.device = found.dwVolumeSerialNumber;
  details.number = (static_cast<uint64_t>(found.nFileIndexHigh) << 32) | found.nFileIndexLow;
  details.size = static_cast<int64_t>((static_cast<uint64_t>(found.nFileSizeHigh) << 32) | found.nFileSizeLow);
  uint64_t ticks = (static_cast<uint64_t>(found.ftLastWriteTime.dwHighDateTime) << 32) |
                   found.ftLastWriteTime.dwLowDateTime;
  details.modified = static_cast<double>(static_cast<int64_t>(ticks / 10000) - 11644473600000);
  details.kind = 'f';
  details.mode = 0666;
  if (isLink(found.dwFileAttributes, tag.ReparseTag)) {
    details.kind = 'l';
  } else if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
    details.kind = 'd';
    details.mode = 0777;
  }
  if ((found.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0) {
    details.mode &= 0555;
  }
  return true;
}

void allowChanges(const std::wstring &path) {
  DWORD attributes = GetFileAttributesW(path.c_str());
  if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0) {
    SetFileAttributesW(path.c_str(), attributes & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY));
  }
}

}

int openFile(const char *path, OpenMode mode) {
  std::wstring wide = widePath(path);
  DWORD access = GENERIC_READ;
  DWORD creation = OPEN_EXISTING;
  int flags = _O_RDONLY | _O_BINARY | _O_NOINHERIT;
  if (mode != OpenMode::Read) {
    access = GENERIC_WRITE;
    creation = CREATE_ALWAYS;
    flags = _O_WRONLY | _O_BINARY | _O_NOINHERIT;
  }
  if (mode == OpenMode::Append) {
    access = FILE_APPEND_DATA | SYNCHRONIZE;
    creation = OPEN_ALWAYS;
    flags |= _O_APPEND;
  }
  DWORD attributes = GetFileAttributesW(wide.c_str());
  if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
    errno = EISDIR;
    return -1;
  }
  HANDLE handle = CreateFileW(wide.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              creation, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (handle == INVALID_HANDLE_VALUE) {
    failWindows();
    return -1;
  }
  int descriptor = _open_osfhandle(reinterpret_cast<intptr_t>(handle), flags);
  if (descriptor == -1) {
    CloseHandle(handle);
    errno = EMFILE;
  }
  return descriptor;
}

int64_t readFile(int descriptor, char *data, size_t size) {
  return _read(descriptor, data, static_cast<unsigned>(size));
}

int64_t writeFile(int descriptor, const char *data, size_t size) {
  int count = _write(descriptor, data, static_cast<unsigned>(size));
  if (count == -1 && errno == EINVAL && _doserrno == ERROR_NO_DATA) {
    errno = EPIPE;
  }
  return count;
}

int64_t writeQuietly(int descriptor, const char *data, size_t size) {
  return writeFile(descriptor, data, size);
}

int closeFile(int descriptor) {
  return _close(descriptor);
}

bool seekFile(int descriptor, int64_t position) {
  if (GetFileType(reinterpret_cast<HANDLE>(_get_osfhandle(descriptor))) != FILE_TYPE_DISK) {
    errno = ESPIPE;
    return false;
  }
  return _lseeki64(descriptor, position, SEEK_SET) != -1;
}

bool describeFile(int descriptor, FileDetails &details) {
  return describeHandle(reinterpret_cast<HANDLE>(_get_osfhandle(descriptor)), details);
}

bool describePath(const char *path, bool followsLinks, FileDetails &details) {
  DWORD flags = 0;
  if (!followsLinks) {
    flags = FILE_FLAG_OPEN_REPARSE_POINT;
  }
  HANDLE handle = openHandle(path, FILE_READ_ATTRIBUTES, flags);
  if (handle == INVALID_HANDLE_VALUE) {
    return failWindows();
  }
  bool result = describeHandle(handle, details);
  CloseHandle(handle);
  return result;
}

bool createFolder(const char *path) {
  return CreateDirectoryW(widePath(path).c_str(), nullptr) != 0 || failWindows();
}

bool removeFolder(const char *path) {
  std::wstring wide = widePath(path);
  DWORD attributes = GetFileAttributesW(wide.c_str());
  if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
    errno = ENOTDIR;
    return false;
  }
  return RemoveDirectoryW(wide.c_str()) != 0 || failWindows();
}

bool removeFile(const char *path) {
  std::wstring wide = widePath(path);
  FileDetails details;
  if (!describePath(path, false, details)) {
    return false;
  }
  if (details.kind == 'd') {
    errno = EPERM;
    return false;
  }
  allowChanges(wide);
  if (details.kind == 'l' && RemoveDirectoryW(wide.c_str()) != 0) {
    return true;
  }
  return DeleteFileW(wide.c_str()) != 0 || failWindows();
}

bool removeTree(const char *path) {
  FileDetails details;
  if (!describePath(path, false, details)) {
    return false;
  }
  if (details.kind != 'd') {
    return removeFile(path);
  }
  std::vector<std::pair<std::string, char>> names;
  if (!listFolder(path, names)) {
    return false;
  }
  for (const auto &[name, kind] : names) {
    if (!removeTree((std::string(path) + "/" + name).c_str())) {
      return false;
    }
  }
  return removeFolder(path);
}

bool listFolder(const char *path, std::vector<std::pair<std::string, char>> &names) {
  FileDetails details;
  if (!describePath(path, true, details)) {
    return false;
  }
  if (details.kind != 'd') {
    errno = ENOTDIR;
    return false;
  }
  WIN32_FIND_DATAW entry = {};
  HANDLE search = FindFirstFileW((widePath(path) + L"\\*").c_str(), &entry);
  if (search == INVALID_HANDLE_VALUE) {
    return GetLastError() == ERROR_FILE_NOT_FOUND || failWindows();
  }
  do {
    std::string name = plainText(entry.cFileName);
    if (name == "." || name == "..") {
      continue;
    }
    char kind = 'f';
    if (isLink(entry.dwFileAttributes, entry.dwReserved0)) {
      kind = 'l';
    } else if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
      kind = 'd';
    }
    names.emplace_back(name, kind);
  } while (FindNextFileW(search, &entry) != 0);
  FindClose(search);
  return true;
}

bool renamePath(const char *from, const char *to) {
  return MoveFileExW(widePath(from).c_str(), widePath(to).c_str(), MOVEFILE_REPLACE_EXISTING) != 0 || failWindows();
}

bool copyContents(int input, int output) {
  std::vector<char> buffer(65536);
  while (true) {
    int count = _read(input, buffer.data(), static_cast<unsigned>(buffer.size()));
    if (count <= 0) {
      return count == 0;
    }
    if (_write(output, buffer.data(), static_cast<unsigned>(count)) != count) {
      return false;
    }
  }
}

bool changeFileMode(int, int32_t) {
  return true;
}

bool changePathMode(const char *path, int32_t mode) {
  std::wstring wide = widePath(path);
  DWORD attributes = GetFileAttributesW(wide.c_str());
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    return failWindows();
  }
  if ((mode & 0200) != 0) {
    attributes &= ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY);
  } else {
    attributes |= FILE_ATTRIBUTE_READONLY;
  }
  return SetFileAttributesW(wide.c_str(), attributes) != 0 || failWindows();
}

bool createLink(const char *target, const char *path) {
  std::string whole = target;
  bool isAbsolute = whole.starts_with('/') || whole.starts_with('\\') || (whole.size() > 1 && whole[1] == ':');
  std::string folder = path;
  size_t end = folder.find_last_of("/\\");
  if (!isAbsolute && end != std::string::npos) {
    whole = folder.substr(0, end + 1) + whole;
  }
  FileDetails details;
  DWORD flags = SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE;
  if (describePath(whole.c_str(), true, details) && details.kind == 'd') {
    flags |= SYMBOLIC_LINK_FLAG_DIRECTORY;
  }
  std::wstring wide = wideText(target);
  std::replace(wide.begin(), wide.end(), L'/', L'\\');
  return CreateSymbolicLinkW(widePath(path).c_str(), wide.c_str(), flags) != 0 || failWindows();
}

bool readLinkTarget(const char *path, std::string &target) {
  HANDLE handle = openHandle(path, FILE_READ_ATTRIBUTES, FILE_FLAG_OPEN_REPARSE_POINT);
  if (handle == INVALID_HANDLE_VALUE) {
    return failWindows();
  }
  struct Link {
    DWORD tag;
    WORD size;
    WORD reserved;
    WORD targetOffset;
    WORD targetLength;
    WORD nameOffset;
    WORD nameLength;
    DWORD flags;
    WCHAR text[1];
  };
  std::vector<char> buffer(MAXIMUM_REPARSE_DATA_BUFFER_SIZE);
  DWORD size = 0;
  bool isRead = DeviceIoControl(handle, FSCTL_GET_REPARSE_POINT, nullptr, 0, buffer.data(),
                                static_cast<DWORD>(buffer.size()), &size, nullptr) != 0;
  if (!isRead) {
    failWindows();
  }
  CloseHandle(handle);
  if (!isRead) {
    return false;
  }
  const auto *link = reinterpret_cast<const Link *>(buffer.data());
  if (link->tag != IO_REPARSE_TAG_SYMLINK) {
    errno = EINVAL;
    return false;
  }
  target = plainPath({link->text + link->nameOffset / sizeof(WCHAR), link->nameLength / sizeof(WCHAR)});
  return true;
}

bool findRealPath(const char *path, std::string &found) {
  HANDLE handle = openHandle(path, FILE_READ_ATTRIBUTES, 0);
  if (handle == INVALID_HANDLE_VALUE) {
    return failWindows();
  }
  std::wstring buffer(32768, L'\0');
  DWORD length = GetFinalPathNameByHandleW(handle, buffer.data(), static_cast<DWORD>(buffer.size()), 0);
  if (length == 0) {
    failWindows();
  }
  CloseHandle(handle);
  buffer.resize(length);
  found = plainPath(buffer);
  return length != 0;
}

bool createTemporaryFolder(std::string &pattern) {
  const char letters[] = "abcdefghijklmnopqrstuvwxyz0123456789";
  size_t start = pattern.size() - 6;
  for (int attempt = 0; attempt < 100; attempt++) {
    for (size_t index = start; index < pattern.size(); index++) {
      unsigned char number = 0;
      BCryptGenRandom(nullptr, &number, 1, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
      pattern[index] = letters[number % 36];
    }
    if (createFolder(pattern.c_str())) {
      return true;
    }
    if (errno != EEXIST) {
      return false;
    }
  }
  return false;
}

std::string temporaryFolder() {
  std::wstring buffer(MAX_PATH + 1, L'\0');
  buffer.resize(GetTempPathW(static_cast<DWORD>(buffer.size()), buffer.data()));
  return plainPath(buffer);
}

bool isTerminal(int descriptor) {
  DWORD mode = 0;
  return GetConsoleMode(reinterpret_cast<HANDLE>(_get_osfhandle(descriptor)), &mode) != 0;
}

int terminalColumns(int descriptor) {
  CONSOLE_SCREEN_BUFFER_INFO details = {};
  if (GetConsoleScreenBufferInfo(reinterpret_cast<HANDLE>(_get_osfhandle(descriptor)), &details) == 0) {
    return 0;
  }
  return details.srWindow.Right - details.srWindow.Left + 1;
}

bool isWindows() {
  return true;
}

}

#endif
