#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace trust {

struct FileDetails {
  uint64_t device = 0;
  uint64_t number = 0;
  int64_t size = 0;
  double modified = 0;
  int32_t mode = 0;
  char kind = 'o';
  bool isPipe = false;
};

enum class OpenMode {
  Read,
  Write,
  Append,
};

int openFile(const char *path, OpenMode mode);
int64_t readFile(int descriptor, char *data, size_t size);
int64_t writeFile(int descriptor, const char *data, size_t size);
int64_t writeQuietly(int descriptor, const char *data, size_t size);
int closeFile(int descriptor);
bool seekFile(int descriptor, int64_t position);
bool describeFile(int descriptor, FileDetails &details);
bool describePath(const char *path, bool followsLinks, FileDetails &details);
bool createFolder(const char *path);
bool removeFolder(const char *path);
bool removeFile(const char *path);
bool removeTree(const char *path);
bool listFolder(const char *path, std::vector<std::pair<std::string, char>> &names);
bool renamePath(const char *from, const char *to);
bool copyContents(int input, int output);
bool changeFileMode(int descriptor, int32_t mode);
bool changePathMode(const char *path, int32_t mode);
bool createLink(const char *target, const char *path);
bool readLinkTarget(const char *path, std::string &target);
bool findRealPath(const char *path, std::string &found);
bool createTemporaryFolder(std::string &pattern);
std::string temporaryFolder();
bool isTerminal(int descriptor);
int terminalColumns(int descriptor);
bool isWindows();

}
