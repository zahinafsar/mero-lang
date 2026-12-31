#pragma once

#include "memory.hpp"
#include "tasks.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace trust {

enum StreamState : int64_t {
  StreamEnd = 0,
  StreamWaits = -1,
  StreamFailed = -2,
};

struct Stream;

struct Cipher {
  int64_t (*read)(Stream &stream, char *data, size_t size);
  int64_t (*write)(Stream &stream, const char *data, size_t size);
  void (*close)(Stream &stream);
};

struct Security {
  void (*accept)(uint64_t stream, uint64_t context);
  void (*release)(uint64_t context);
};

extern const Security *security;

class Buffer {
public:
  Buffer() = default;
  Buffer(const Buffer &) = delete;
  Buffer &operator=(const Buffer &) = delete;
  ~Buffer();

  char *begin() const { return storage + first; }
  size_t size() const { return last - first; }
  std::string_view view() const { return {storage + first, last - first}; }
  char *reserve(size_t count);
  size_t room() const { return capacity - last; }
  void commit(size_t count) { last += count; }
  void append(const char *data, size_t count);
  void append(std::string_view text) { append(text.data(), text.size()); }
  void consume(size_t count);

private:
  char *storage = nullptr;
  size_t first = 0;
  size_t last = 0;
  size_t capacity = 0;
};

struct Header {
  uint32_t name;
  uint32_t nameLength;
  uint32_t value;
  uint32_t valueLength;
};

struct Message {
  size_t scanned = 0;
  size_t headLength = 0;
  size_t bodyStart = 0;
  size_t bodyLength = 0;
  size_t decoded = 0;
  int32_t status = 0;
  uint32_t method = 0;
  uint32_t methodLength = 0;
  uint32_t target = 0;
  uint32_t targetLength = 0;
  bool hasLength = false;
  bool isChunked = false;
  bool isOld = false;
  bool isKept = false;
  bool isResponse = false;
  std::vector<Header> headers;
};

struct Stream {
  Watch *watch = nullptr;
  const Cipher *cipher = nullptr;
  void *session = nullptr;
  bool readNeedsWrite = false;
  bool writeNeedsRead = false;
  bool hasEnded = false;
  Buffer input;
  Buffer output;
  Message message;
  int64_t idleIndex = -1;
  std::string host;
  uint32_t port = 0;
};

Stream &streamOf(uint64_t handle);
uint64_t handleOf(Stream *stream);
int64_t receiveBytes(int descriptor, char *data, size_t size);
int64_t sendBytes(int descriptor, const char *data, size_t size);
int64_t readSocket(Stream &stream, char *data, size_t size);
int64_t writeSocket(Stream &stream, const char *data, size_t size);
int64_t fillInput(Stream &stream);
bool flushStream(Stream &stream);
void destroyStream(Stream &stream);
uint64_t acceptFrom(Stream &listener);

}
