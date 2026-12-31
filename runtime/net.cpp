#include "net.hpp"

#include "platform.hpp"
#include "system.hpp"

#ifndef __wasm__

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <pthread.h>

#ifdef _WIN32
#include "windows.hpp"
#include <mstcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace trust {

const Security *security = nullptr;

Buffer::~Buffer() {
  std::free(storage);
}

char *Buffer::reserve(size_t count) {
  if (capacity - last >= count) {
    return storage + last;
  }
  size_t used = size();
  if (first > 0 && capacity - used >= count && first >= used) {
    std::memmove(storage, storage + first, used);
  } else {
    size_t wanted = std::max<size_t>(capacity * 2, 4096);
    while (wanted - used < count) {
      wanted *= 2;
    }
    auto *next = static_cast<char *>(std::malloc(wanted));
    if (next == nullptr) {
      fail("out of memory", librarySite());
    }
    if (used > 0) {
      std::memcpy(next, storage + first, used);
    }
    std::free(storage);
    storage = next;
    capacity = wanted;
  }
  first = 0;
  last = used;
  return storage + last;
}

void Buffer::append(const char *data, size_t count) {
  if (count > 0) {
    std::memcpy(reserve(count), data, count);
    last += count;
  }
}

void Buffer::consume(size_t count) {
  first += count;
  if (first == last) {
    first = 0;
    last = 0;
    if (capacity > 256 * 1024) {
      std::free(storage);
      storage = nullptr;
      capacity = 0;
    }
  }
}

Stream &streamOf(uint64_t handle) {
  return *reinterpret_cast<Stream *>(static_cast<uintptr_t>(handle));
}

uint64_t handleOf(Stream *stream) {
  return reinterpret_cast<uintptr_t>(stream);
}

namespace {

struct Lookup {
  std::string host;
  uint32_t port = 0;
  addrinfo *found = nullptr;
  std::vector<addrinfo *> list;
  int problem = 0;
  Loop *loop = nullptr;
  Task *task = nullptr;
};

struct Peer {
  sockaddr_storage address = {};
  socklen_t length = sizeof(sockaddr_storage);
};

struct Datagrams {
  Stream stream;
  Peer sender;
  std::unique_ptr<char[]> data = std::make_unique_for_overwrite<char[]>(65536);
  size_t length = 0;
};

Lookup &lookupOf(uint64_t handle) {
  return *reinterpret_cast<Lookup *>(static_cast<uintptr_t>(handle));
}

Datagrams &datagramsOf(uint64_t handle) {
  return *reinterpret_cast<Datagrams *>(static_cast<uintptr_t>(handle));
}

#ifdef _WIN32

using OptionValue = const char *;

void closeSocket(int descriptor) {
  closesocket(static_cast<SOCKET>(descriptor));
}

void prepareSocket(int descriptor) {
  u_long on = 1;
  ioctlsocket(static_cast<SOCKET>(descriptor), FIONBIO, &on);
}

#else

using OptionValue = const void *;

void startSockets() {}

bool failSocket() {
  return false;
}

void closeSocket(int descriptor) {
  close(descriptor);
}

void prepareSocket(int descriptor) {
  fcntl(descriptor, F_SETFD, FD_CLOEXEC);
  fcntl(descriptor, F_SETFL, O_NONBLOCK);
#ifdef SO_NOSIGPIPE
  int on = 1;
  setsockopt(descriptor, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
}

#endif

void setOption(int descriptor, int level, int option, int value) {
  setsockopt(descriptor, level, option, reinterpret_cast<OptionValue>(&value), sizeof(value));
}

int resolve(Lookup &lookup, int flags) {
  startSockets();
  addrinfo hints = {};
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = flags | AI_NUMERICSERV;
  std::string port = std::to_string(lookup.port);
  const char *host = lookup.host.c_str();
  if (lookup.host.empty()) {
    host = nullptr;
  }
  int problem = getaddrinfo(host, port.c_str(), &hints, &lookup.found);
  if (problem != 0) {
    lookup.found = nullptr;
    return problem;
  }
  for (addrinfo *entry = lookup.found; entry != nullptr; entry = entry->ai_next) {
    lookup.list.push_back(entry);
  }
  return 0;
}

void *runLookup(void *argument) {
  auto &lookup = *static_cast<Lookup *>(argument);
  lookup.problem = resolve(lookup, 0);
  finishJob(lookup.loop, lookup.task, SignalReady);
  return nullptr;
}

bool isWaiting(int code) {
  return code == EAGAIN || code == EWOULDBLOCK;
}

int openSocket(int family, int type) {
  int descriptor = static_cast<int>(socket(family, type, 0));
  if (descriptor == -1) {
    failSocket();
    setFailure(errno);
    return -1;
  }
  prepareSocket(descriptor);
  return descriptor;
}

void sendAtOnce(int descriptor) {
  setOption(descriptor, IPPROTO_TCP, TCP_NODELAY, 1);
}

Stream *createStream(int descriptor) {
  auto *stream = new Stream();
  stream->watch = new Watch();
  stream->watch->descriptor = descriptor;
  return stream;
}

Text addressText(const Peer &peer) {
  char text[NI_MAXHOST];
  if (getnameinfo(reinterpret_cast<const sockaddr *>(&peer.address), peer.length, text, sizeof(text), nullptr, 0,
                  NI_NUMERICHOST) != 0) {
    return copyText("");
  }
  return copyText(text);
}

double portOf(const Peer &peer) {
  if (peer.address.ss_family == AF_INET6) {
    return ntohs(reinterpret_cast<const sockaddr_in6 *>(&peer.address)->sin6_port);
  }
  return ntohs(reinterpret_cast<const sockaddr_in *>(&peer.address)->sin_port);
}

Peer remoteOf(const Stream &stream) {
  Peer peer;
  if (getpeername(stream.watch->descriptor, reinterpret_cast<sockaddr *>(&peer.address), &peer.length) != 0) {
    peer = Peer();
  }
  return peer;
}

Peer localOf(int descriptor) {
  Peer peer;
  getsockname(descriptor, reinterpret_cast<sockaddr *>(&peer.address), &peer.length);
  return peer;
}

int bindSocket(const char *host, int64_t length, double port, int type) {
  Lookup lookup;
  lookup.host.assign(host, static_cast<size_t>(length));
  lookup.port = static_cast<uint32_t>(port);
  if (resolve(lookup, AI_PASSIVE | AI_NUMERICHOST) != 0) {
    setFailure(EADDRNOTAVAIL);
    return -1;
  }
  const addrinfo &entry = *lookup.list[0];
  int descriptor = openSocket(entry.ai_family, type);
  if (descriptor != -1) {
#ifndef _WIN32
    if (type == SOCK_STREAM) {
      setOption(descriptor, SOL_SOCKET, SO_REUSEADDR, 1);
    }
#endif
    if (bind(descriptor, entry.ai_addr, entry.ai_addrlen) != 0) {
      failSocket();
      setFailure(errno);
      closeSocket(descriptor);
      descriptor = -1;
    }
  }
  freeaddrinfo(lookup.found);
  return descriptor;
}

}

int64_t receiveBytes(int descriptor, char *data, size_t size) {
#ifdef _WIN32
  int count = recv(static_cast<SOCKET>(descriptor), data, static_cast<int>(std::min<size_t>(size, 1 << 30)), 0);
  if (count < 0) {
    failSocket();
  }
  return count;
#else
  return recv(descriptor, data, size, 0);
#endif
}

int64_t sendBytes(int descriptor, const char *data, size_t size) {
#ifdef _WIN32
  int count = send(static_cast<SOCKET>(descriptor), data, static_cast<int>(std::min<size_t>(size, 1 << 30)), 0);
  if (count < 0) {
    failSocket();
  }
  return count;
#elif defined(SO_NOSIGPIPE)
  return send(descriptor, data, size, 0);
#else
  return send(descriptor, data, size, MSG_NOSIGNAL);
#endif
}

int64_t readSocket(Stream &stream, char *data, size_t size) {
  while (true) {
    int64_t count = receiveBytes(stream.watch->descriptor, data, size);
    if (count >= 0) {
      return count;
    }
    if (isWaiting(errno)) {
      return StreamWaits;
    }
    if (errno != EINTR) {
      setFailure(errno);
      return StreamFailed;
    }
  }
}

int64_t writeSocket(Stream &stream, const char *data, size_t size) {
  while (true) {
    int64_t count = sendBytes(stream.watch->descriptor, data, size);
    if (count >= 0) {
      return count;
    }
    if (isWaiting(errno)) {
      return StreamWaits;
    }
    if (errno != EINTR) {
      setFailure(errno);
      return StreamFailed;
    }
  }
}

namespace {

int64_t readFrom(Stream &stream, char *data, size_t size) {
  if (stream.hasEnded) {
    return StreamEnd;
  }
  int64_t count = 0;
  if (stream.cipher != nullptr) {
    count = stream.cipher->read(stream, data, size);
  } else {
    count = readSocket(stream, data, size);
  }
  if (count == StreamEnd) {
    stream.hasEnded = true;
  }
  return count;
}

int64_t writeTo(Stream &stream, const char *data, size_t size) {
  if (stream.cipher != nullptr) {
    return stream.cipher->write(stream, data, size);
  }
  return writeSocket(stream, data, size);
}

}

int64_t fillInput(Stream &stream) {
  if (stream.input.room() < 4096) {
    stream.input.reserve(std::max<size_t>(4096, std::min<size_t>(stream.input.size(), 1 << 20)));
  }
  int64_t count = readFrom(stream, stream.input.reserve(1), stream.input.room());
  if (count > 0) {
    stream.input.commit(static_cast<size_t>(count));
  }
  return count;
}

bool flushStream(Stream &stream) {
  while (stream.output.size() > 0) {
    int64_t count = writeTo(stream, stream.output.begin(), stream.output.size());
    if (count == StreamWaits) {
      return false;
    }
    if (count < 0) {
      return true;
    }
    stream.output.consume(static_cast<size_t>(count));
  }
  return true;
}

void destroyStream(Stream &stream) {
  if (stream.cipher != nullptr) {
    stream.cipher->close(stream);
  }
  closeWatch(stream.watch);
  delete &stream;
}

uint64_t acceptFrom(Stream &listener) {
  while (true) {
    int descriptor = static_cast<int>(accept(listener.watch->descriptor, nullptr, nullptr));
    if (descriptor != -1) {
      prepareSocket(descriptor);
      sendAtOnce(descriptor);
      return handleOf(createStream(descriptor));
    }
    failSocket();
    if (isWaiting(errno)) {
      return 0;
    }
    if (errno != EINTR && errno != ECONNABORTED) {
      setFailure(errno);
      return 0;
    }
  }
}

}

using namespace trust;

extern "C" {

void trust_accept_tls(uint64_t handle, uint64_t context) {
  security->accept(handle, context);
}

void trust_free_tls(uint64_t context) {
  security->release(context);
}

uint64_t trust_start_lookup(const char *host, int64_t length, double port) {
  auto *lookup = new Lookup();
  lookup->host.assign(host, static_cast<size_t>(length));
  lookup->port = static_cast<uint32_t>(port);
  if (resolve(*lookup, AI_NUMERICHOST) == 0) {
    return reinterpret_cast<uintptr_t>(lookup);
  }
  beginJob();
  lookup->loop = currentLoop();
  lookup->task = currentTask();
  pthread_t thread;
  int problem = pthread_create(&thread, nullptr, runLookup, lookup);
  if (problem != 0) {
    fail("the system cannot start another thread", librarySite());
  }
  pthread_detach(thread);
  return reinterpret_cast<uintptr_t>(lookup);
}

int32_t trust_is_looking(uint64_t handle) {
  if (lookupOf(handle).task != nullptr) {
    return 1;
  }
  return 0;
}

Text trust_lookup_problem(uint64_t handle) {
  const Lookup &lookup = lookupOf(handle);
  if (lookup.problem == 0) {
    return {"", 0};
  }
  if (lookup.problem == EAI_NONAME) {
    return staticText("no such host");
  }
  return staticText(gai_strerror(lookup.problem));
}

int32_t trust_lookup_count(uint64_t handle) {
  return static_cast<int32_t>(lookupOf(handle).list.size());
}

Text trust_lookup_address(uint64_t handle, int32_t index) {
  const addrinfo &entry = *lookupOf(handle).list[static_cast<size_t>(index)];
  Peer peer;
  std::memcpy(&peer.address, entry.ai_addr, entry.ai_addrlen);
  peer.length = static_cast<socklen_t>(entry.ai_addrlen);
  return addressText(peer);
}

void trust_free_lookup(uint64_t handle) {
  Lookup &lookup = lookupOf(handle);
  if (lookup.found != nullptr) {
    freeaddrinfo(lookup.found);
  }
  delete &lookup;
}

uint64_t trust_open_connection(uint64_t handle, int32_t index) {
  clearFailure();
  const addrinfo &entry = *lookupOf(handle).list[static_cast<size_t>(index)];
  int descriptor = openSocket(entry.ai_family, SOCK_STREAM);
  if (descriptor == -1) {
    return 0;
  }
  sendAtOnce(descriptor);
  bool isOpen = connect(descriptor, entry.ai_addr, entry.ai_addrlen) == 0 || failSocket();
  if (!isOpen && errno != EINPROGRESS && errno != EINTR && !(isWindows() && errno == EAGAIN)) {
    setFailure(errno);
    closeSocket(descriptor);
    return 0;
  }
  return handleOf(createStream(descriptor));
}

void trust_check_connection(uint64_t handle) {
  clearFailure();
  int code = 0;
  socklen_t size = sizeof(code);
  getsockopt(streamOf(handle).watch->descriptor, SOL_SOCKET, SO_ERROR, reinterpret_cast<char *>(&code), &size);
#ifdef _WIN32
  if (code != 0) {
    WSASetLastError(code);
    failSocket();
    code = errno;
  }
#endif
  if (code != 0) {
    setFailure(code);
  }
}

uint64_t trust_open_listener(const char *host, int64_t length, double port, double backlog) {
  clearFailure();
  int descriptor = bindSocket(host, length, port, SOCK_STREAM);
  if (descriptor == -1) {
    return 0;
  }
  if (listen(descriptor, static_cast<int>(backlog)) != 0) {
    failSocket();
    setFailure(errno);
    closeSocket(descriptor);
    return 0;
  }
  return handleOf(createStream(descriptor));
}

uint64_t trust_accept_stream(uint64_t handle) {
  clearFailure();
  return acceptFrom(streamOf(handle));
}

void trust_await_stream(uint64_t handle, int32_t writes, double milliseconds) {
  Stream &stream = streamOf(handle);
  bool direction = writes != 0;
  if (direction && stream.writeNeedsRead) {
    direction = false;
  } else if (!direction && stream.readNeedsWrite) {
    direction = true;
  }
  awaitWatch(stream.watch, direction, milliseconds);
}

double trust_fill_stream(uint64_t handle) {
  clearFailure();
  return static_cast<double>(fillInput(streamOf(handle)));
}

double trust_read_stream(uint64_t handle, unsigned char *data, int64_t size) {
  clearFailure();
  Stream &stream = streamOf(handle);
  if (size == 0) {
    return 0;
  }
  if (stream.input.size() > 0) {
    size_t count = std::min(stream.input.size(), static_cast<size_t>(size));
    std::memcpy(data, stream.input.begin(), count);
    stream.input.consume(count);
    return static_cast<double>(count);
  }
  return static_cast<double>(readFrom(stream, reinterpret_cast<char *>(data), static_cast<size_t>(size)));
}

double trust_buffered_bytes(uint64_t handle) {
  return static_cast<double>(streamOf(handle).input.size());
}

double trust_find_line(uint64_t handle, double from) {
  const Buffer &input = streamOf(handle).input;
  size_t start = static_cast<size_t>(from);
  if (start >= input.size()) {
    return -1;
  }
  const void *found = std::memchr(input.begin() + start, '\n', input.size() - start);
  if (found == nullptr) {
    return -1;
  }
  return static_cast<double>(static_cast<const char *>(found) - input.begin());
}

Text trust_take_input(uint64_t handle, double count, double skipped) {
  Buffer &input = streamOf(handle).input;
  Text text = copyText({input.begin(), static_cast<size_t>(count)});
  input.consume(static_cast<size_t>(count + skipped));
  return text;
}

int32_t trust_input_ends_with_return(uint64_t handle, double length) {
  if (length >= 1 && streamOf(handle).input.begin()[static_cast<size_t>(length) - 1] == '\r') {
    return 1;
  }
  return 0;
}

int32_t trust_write_stream(uint64_t handle, const char *data, int64_t length) {
  clearFailure();
  Stream &stream = streamOf(handle);
  size_t size = static_cast<size_t>(length);
  while (stream.output.size() == 0 && size > 0) {
    int64_t count = writeTo(stream, data, size);
    if (count == StreamFailed) {
      return 1;
    }
    if (count == StreamWaits) {
      break;
    }
    data += count;
    size -= static_cast<size_t>(count);
  }
  if (size == 0) {
    return 1;
  }
  stream.output.append(data, size);
  if (flushStream(stream)) {
    return 1;
  }
  return 0;
}

int32_t trust_write_stream_bytes(uint64_t handle, const unsigned char *data, int64_t length) {
  return trust_write_stream(handle, reinterpret_cast<const char *>(data), length);
}

int32_t trust_flush_stream(uint64_t handle) {
  clearFailure();
  if (flushStream(streamOf(handle))) {
    return 1;
  }
  return 0;
}

void trust_end_stream(uint64_t handle) {
  Stream &stream = streamOf(handle);
  if (stream.cipher != nullptr) {
    stream.cipher->close(stream);
    stream.cipher = nullptr;
  }
#ifdef _WIN32
  shutdown(static_cast<SOCKET>(stream.watch->descriptor), SD_SEND);
#else
  shutdown(stream.watch->descriptor, SHUT_WR);
#endif
}

void trust_close_stream(uint64_t handle) {
  destroyStream(streamOf(handle));
}

double trust_local_port(uint64_t handle) {
  return portOf(localOf(streamOf(handle).watch->descriptor));
}

Text trust_remote_address(uint64_t handle) {
  return addressText(remoteOf(streamOf(handle)));
}

double trust_remote_port(uint64_t handle) {
  return portOf(remoteOf(streamOf(handle)));
}

uint64_t trust_open_datagrams(const char *host, int64_t length, double port) {
  clearFailure();
  int descriptor = bindSocket(host, length, port, SOCK_DGRAM);
  if (descriptor == -1) {
    return 0;
  }
  auto *datagrams = new Datagrams();
  datagrams->stream.watch = new Watch();
  datagrams->stream.watch->descriptor = descriptor;
  return reinterpret_cast<uintptr_t>(datagrams);
}

double trust_datagram_port(uint64_t handle) {
  return portOf(localOf(datagramsOf(handle).stream.watch->descriptor));
}

int32_t trust_receive_datagram(uint64_t handle) {
  clearFailure();
  Datagrams &datagrams = datagramsOf(handle);
  while (true) {
    datagrams.sender.length = sizeof(sockaddr_storage);
    ssize_t count = recvfrom(datagrams.stream.watch->descriptor, datagrams.data.get(), 65536, 0,
                             reinterpret_cast<sockaddr *>(&datagrams.sender.address), &datagrams.sender.length);
    if (count >= 0) {
      datagrams.length = static_cast<size_t>(count);
      return 1;
    }
    failSocket();
    if (isWindows() && errno == ECONNRESET) {
      continue;
    }
    if (isWaiting(errno)) {
      return 0;
    }
    if (errno != EINTR) {
      setFailure(errno);
      return 1;
    }
  }
}

void trust_await_datagram(uint64_t handle, int32_t writes, double milliseconds) {
  awaitWatch(datagramsOf(handle).stream.watch, writes != 0, milliseconds);
}

Text trust_datagram_text(uint64_t handle) {
  const Datagrams &datagrams = datagramsOf(handle);
  return copyText({datagrams.data.get(), datagrams.length});
}

Text trust_sender_address(uint64_t handle) {
  return addressText(datagramsOf(handle).sender);
}

double trust_sender_port(uint64_t handle) {
  return portOf(datagramsOf(handle).sender);
}

int32_t trust_send_datagram(uint64_t handle, uint64_t lookup, const char *data, int64_t length) {
  clearFailure();
  int descriptor = datagramsOf(handle).stream.watch->descriptor;
  int family = localOf(descriptor).address.ss_family;
  for (const addrinfo *entry : lookupOf(lookup).list) {
    if (entry->ai_family != family) {
      continue;
    }
    while (true) {
      if (sendto(descriptor, data, static_cast<size_t>(length), 0, entry->ai_addr, entry->ai_addrlen) >= 0) {
        return 1;
      }
      failSocket();
      if (isWaiting(errno) || errno == ENOBUFS) {
        return 0;
      }
      if (errno != EINTR) {
        setFailure(errno);
        return 1;
      }
    }
  }
  setFailure(EAFNOSUPPORT);
  return 1;
}

void trust_close_datagrams(uint64_t handle) {
  Datagrams &datagrams = datagramsOf(handle);
  closeWatch(datagrams.stream.watch);
  delete &datagrams;
}

}

#endif
