#include "lock.hpp"
#include "net.hpp"
#include "system.hpp"
#include "threads.hpp"

#ifndef __wasm__

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <deque>
#include <unordered_map>

using namespace mero;

extern "C" int32_t mero_is_target(const char *data, int64_t length);

namespace {

constexpr size_t headLimit = 64 * 1024;
constexpr size_t headerLimit = 256;

enum Parsed : int32_t {
  ParsedDone = 1,
  ParsedPartly = 0,
  ParsedWrong = -1,
  ParsedTooLarge = -2,
};

constexpr std::array<bool, 256> createTokens() {
  std::array<bool, 256> known = {};
  for (const char *character = "!#$%&'*+-.^_`|~0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
       *character != '\0'; character++) {
    known[static_cast<unsigned char>(*character)] = true;
  }
  return known;
}

constexpr std::array<bool, 256> tokens = createTokens();

bool isToken(std::string_view text) {
  return !text.empty() &&
         std::all_of(text.begin(), text.end(), [](char each) { return tokens[static_cast<unsigned char>(each)]; });
}

bool isValue(std::string_view text) {
  return std::all_of(text.begin(), text.end(), [](char each) {
    auto code = static_cast<unsigned char>(each);
    return (code >= 32 && code != 127) || code == '\t';
  });
}

char lower(char character) {
  if (character >= 'A' && character <= 'Z') {
    return static_cast<char>(character + 32);
  }
  return character;
}

bool isSame(std::string_view left, std::string_view right) {
  return left.size() == right.size() && std::equal(left.begin(), left.end(), right.begin(), [](char a, char b) {
           return lower(a) == lower(b);
         });
}

std::string_view trim(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
    text.remove_prefix(1);
  }
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
    text.remove_suffix(1);
  }
  return text;
}

template <typename Visit> void eachPart(std::string_view list, Visit visit) {
  while (true) {
    size_t comma = list.find(',');
    visit(trim(list.substr(0, comma)));
    if (comma == std::string_view::npos) {
      return;
    }
    list.remove_prefix(comma + 1);
  }
}

bool parseLength(std::string_view text, size_t &length) {
  if (text.empty() || text.size() > 15) {
    return false;
  }
  size_t value = 0;
  for (char character : text) {
    if (character < '0' || character > '9') {
      return false;
    }
    value = value * 10 + static_cast<size_t>(character - '0');
  }
  length = value;
  return true;
}

std::string_view sliceOf(const Stream &stream, uint32_t start, uint32_t length) {
  return {stream.input.begin() + start, length};
}

bool parseRequestLine(Message &message, std::string_view line) {
  size_t first = line.find(' ');
  size_t last = line.rfind(' ');
  if (first == std::string_view::npos || first == last) {
    return false;
  }
  std::string_view method = line.substr(0, first);
  std::string_view target = line.substr(first + 1, last - first - 1);
  std::string_view version = line.substr(last + 1);
  bool isPlain = !target.empty() && std::all_of(target.begin(), target.end(), [](char each) {
    auto code = static_cast<unsigned char>(each);
    return code > 32 && code != 127;
  });
  if (!isToken(method) || !isPlain || (version != "HTTP/1.1" && version != "HTTP/1.0")) {
    return false;
  }
  if (target[0] != '/' && target != "*" && target.find("://") == std::string_view::npos && method != "CONNECT") {
    return false;
  }
  message.method = 0;
  message.methodLength = static_cast<uint32_t>(first);
  message.target = static_cast<uint32_t>(first + 1);
  message.targetLength = static_cast<uint32_t>(target.size());
  message.isOld = version == "HTTP/1.0";
  return true;
}

bool parseStatusLine(Message &message, std::string_view line) {
  bool isKnown = line.starts_with("HTTP/1.1 ") || line.starts_with("HTTP/1.0 ");
  if (!isKnown || line.size() < 12 || (line.size() > 12 && line[12] != ' ')) {
    return false;
  }
  size_t status = 0;
  if (!parseLength(line.substr(9, 3), status) || status < 100) {
    return false;
  }
  message.status = static_cast<int32_t>(status);
  message.isOld = line[7] == '0';
  return true;
}

bool parseHeaders(Stream &stream, std::string_view head, size_t position) {
  Message &message = stream.message;
  size_t hosts = 0;
  bool closes = false;
  bool keeps = false;
  while (position < head.size()) {
    size_t end = head.find("\r\n", position);
    std::string_view line = head.substr(position, end - position);
    size_t colon = line.find(':');
    if (colon == std::string_view::npos || !isToken(line.substr(0, colon))) {
      return false;
    }
    std::string_view name = line.substr(0, colon);
    std::string_view value = trim(line.substr(colon + 1));
    if (!isValue(value) || message.headers.size() == headerLimit) {
      return false;
    }
    message.headers.push_back({static_cast<uint32_t>(position), static_cast<uint32_t>(colon),
                               static_cast<uint32_t>(value.data() - head.data()), static_cast<uint32_t>(value.size())});
    if (value.empty()) {
      message.headers.back().value = static_cast<uint32_t>(position + colon + 1);
    }
    if (isSame(name, "content-length")) {
      size_t length = 0;
      if (!parseLength(value, length) || (message.hasLength && length != message.bodyLength)) {
        return false;
      }
      message.hasLength = true;
      message.bodyLength = length;
    } else if (isSame(name, "transfer-encoding")) {
      if (message.isChunked || !isSame(value, "chunked")) {
        return false;
      }
      message.isChunked = true;
    } else if (isSame(name, "connection")) {
      eachPart(value, [&](std::string_view part) {
        closes = closes || isSame(part, "close");
        keeps = keeps || isSame(part, "keep-alive");
      });
    } else if (isSame(name, "host")) {
      hosts++;
    }
    position = end + 2;
  }
  if (message.isChunked && (message.hasLength || message.isOld)) {
    return false;
  }
  if (!message.isResponse && (hosts > 1 || (hosts == 0 && !message.isOld))) {
    return false;
  }
  message.isKept = !closes && (!message.isOld || keeps);
  return true;
}

int32_t parseHead(Stream &stream, bool isResponse) {
  Message &message = stream.message;
  std::string_view text = stream.input.view();
  if (message.scanned == 0) {
    while (text.starts_with("\r\n")) {
      stream.input.consume(2);
      text = stream.input.view();
    }
  }
  size_t from = 0;
  if (message.scanned > 3) {
    from = message.scanned - 3;
  }
  size_t end = text.find("\r\n\r\n", from);
  if (end == std::string_view::npos) {
    message.scanned = text.size();
    if (text.size() > headLimit) {
      return ParsedTooLarge;
    }
    return ParsedPartly;
  }
  if (end > headLimit) {
    return ParsedTooLarge;
  }
  message = {.headers = std::move(message.headers)};
  message.headers.clear();
  message.isResponse = isResponse;
  std::string_view head = text.substr(0, end + 2);
  size_t lineEnd = head.find("\r\n");
  std::string_view line = head.substr(0, lineEnd);
  bool isValid = false;
  if (isResponse) {
    isValid = parseStatusLine(message, line);
  } else {
    isValid = parseRequestLine(message, line);
  }
  if (!isValid || !parseHeaders(stream, head, lineEnd + 2)) {
    return ParsedWrong;
  }
  message.headLength = end + 4;
  message.bodyStart = end + 4;
  message.scanned = end + 4;
  return ParsedDone;
}

int32_t parseChunks(Stream &stream, size_t limit) {
  Message &message = stream.message;
  while (true) {
    std::string_view text = stream.input.view();
    size_t end = text.find("\r\n", message.scanned);
    if (end == std::string_view::npos) {
      if (text.size() - message.scanned > 1024) {
        return ParsedWrong;
      }
      return ParsedPartly;
    }
    std::string_view line = text.substr(message.scanned, end - message.scanned);
    line = trim(line.substr(0, line.find(';')));
    if (line.empty() || line.size() > 8) {
      return ParsedWrong;
    }
    size_t size = 0;
    for (char character : line) {
      char digit = lower(character);
      if (digit >= '0' && digit <= '9') {
        size = size * 16 + static_cast<size_t>(digit - '0');
      } else if (digit >= 'a' && digit <= 'f') {
        size = size * 16 + static_cast<size_t>(digit - 'a' + 10);
      } else {
        return ParsedWrong;
      }
    }
    if (size == 0) {
      size_t position = end + 2;
      while (true) {
        size_t next = text.find("\r\n", position);
        if (next == std::string_view::npos) {
          if (text.size() - position > headLimit) {
            return ParsedTooLarge;
          }
          return ParsedPartly;
        }
        if (next == position) {
          break;
        }
        position = next + 2;
      }
      message.scanned = position + 2;
      message.bodyLength = message.decoded;
      return ParsedDone;
    }
    if (message.decoded + size > limit) {
      return ParsedTooLarge;
    }
    if (text.size() < end + 2 + size + 2) {
      return ParsedPartly;
    }
    if (text.substr(end + 2 + size, 2) != "\r\n") {
      return ParsedWrong;
    }
    char *start = stream.input.begin();
    std::memmove(start + message.bodyStart + message.decoded, start + end + 2, size);
    message.decoded += size;
    message.scanned = end + 2 + size + 2;
  }
}

int32_t parseBody(Stream &stream, size_t limit, bool hasNone) {
  Message &message = stream.message;
  bool isEmpty = hasNone || (message.isResponse && (message.status == 204 || message.status == 304 || message.status < 200));
  if (isEmpty) {
    message.bodyLength = 0;
    message.scanned = message.bodyStart;
    return ParsedDone;
  }
  if (message.isChunked) {
    return parseChunks(stream, limit);
  }
  if (message.isResponse && !message.hasLength) {
    message.isKept = false;
    message.bodyLength = stream.input.size() - message.bodyStart;
    message.scanned = stream.input.size();
    if (message.bodyLength > limit) {
      return ParsedTooLarge;
    }
    if (stream.hasEnded) {
      return ParsedDone;
    }
    return ParsedPartly;
  }
  if (message.bodyLength > limit) {
    return ParsedTooLarge;
  }
  if (stream.input.size() - message.bodyStart < message.bodyLength) {
    return ParsedPartly;
  }
  message.scanned = message.bodyStart + message.bodyLength;
  return ParsedDone;
}

Text viewText(std::string_view text) {
  if (text.empty()) {
    return {"", 0};
  }
  return {text.data(), static_cast<int64_t>(text.size())};
}

std::string_view reasonOf(int32_t status) {
  switch (status) {
  case 100: return "Continue";
  case 101: return "Switching Protocols";
  case 200: return "OK";
  case 201: return "Created";
  case 202: return "Accepted";
  case 204: return "No Content";
  case 206: return "Partial Content";
  case 301: return "Moved Permanently";
  case 302: return "Found";
  case 303: return "See Other";
  case 304: return "Not Modified";
  case 307: return "Temporary Redirect";
  case 308: return "Permanent Redirect";
  case 400: return "Bad Request";
  case 401: return "Unauthorized";
  case 403: return "Forbidden";
  case 404: return "Not Found";
  case 405: return "Method Not Allowed";
  case 408: return "Request Timeout";
  case 409: return "Conflict";
  case 410: return "Gone";
  case 411: return "Length Required";
  case 413: return "Content Too Large";
  case 415: return "Unsupported Media Type";
  case 422: return "Unprocessable Content";
  case 429: return "Too Many Requests";
  case 431: return "Request Header Fields Too Large";
  case 500: return "Internal Server Error";
  case 501: return "Not Implemented";
  case 502: return "Bad Gateway";
  case 503: return "Service Unavailable";
  case 504: return "Gateway Timeout";
  default: return "Status";
  }
}

std::string_view dateHeader() {
  thread_local char text[64];
  thread_local size_t length = 0;
  thread_local time_t shown = 0;
  time_t now = std::time(nullptr);
  if (now != shown) {
    shown = now;
    tm parts = {};
#ifdef _WIN32
    gmtime_s(&parts, &now);
#else
    gmtime_r(&now, &parts);
#endif
    length = std::strftime(text, sizeof(text), "date: %a, %d %b %Y %H:%M:%S GMT\r\n", &parts);
  }
  return {text, length};
}

void appendNumber(Buffer &output, size_t value) {
  char digits[24];
  size_t position = sizeof(digits);
  do {
    digits[--position] = static_cast<char>('0' + value % 10);
    value /= 10;
  } while (value > 0);
  output.append(digits + position, sizeof(digits) - position);
}

struct Worker {
  Lock guard;
  std::deque<Stream *> waiting;
  Loop *loop = nullptr;
  Task *task = nullptr;
  std::atomic<int64_t> load = 0;
  std::atomic<bool> isClosing = false;
  std::vector<Stream *> idle;
  Clock clock;
};

Worker &workerOf(uint64_t handle) {
  return *reinterpret_cast<Worker *>(static_cast<uintptr_t>(handle));
}

void wakeWorker(Worker &worker) {
  if (worker.task != nullptr) {
    finishJob(worker.loop, std::exchange(worker.task, nullptr), SignalReady);
  }
}

struct Pool {
  std::unordered_map<std::string, std::vector<Stream *>> idle;
  size_t count = 0;
};

constexpr size_t poolLimit = 64;

thread_local Pool pool;

struct Url {
  bool isSecure = false;
  std::string name;
  std::string host;
  std::string target;
  uint32_t port = 0;
};

thread_local Url url;

bool readUrl(std::string_view text, Url &result) {
  std::string scheme;
  size_t mark = text.find("://");
  if (mark == std::string_view::npos) {
    return false;
  }
  for (char character : text.substr(0, mark)) {
    scheme += lower(character);
  }
  if (scheme != "http" && scheme != "https") {
    return false;
  }
  result.isSecure = scheme == "https";
  text.remove_prefix(mark + 3);
  text = text.substr(0, text.find('#'));
  size_t end = text.find_first_of("/?");
  std::string_view place = text.substr(0, end);
  result.target.clear();
  if (end != std::string_view::npos) {
    result.target = text.substr(end);
  }
  if (result.target.empty() || result.target[0] != '/') {
    result.target.insert(0, "/");
  }
  if (mero_is_target(text.data(), static_cast<int64_t>(text.size())) == 0 ||
      place.find('@') != std::string_view::npos || place.find('\\') != std::string_view::npos) {
    return false;
  }
  size_t colon = place.rfind(':');
  if (place.starts_with("[")) {
    size_t close = place.find(']');
    if (close == std::string_view::npos || (close + 1 != place.size() && place[close + 1] != ':')) {
      return false;
    }
    result.name = place.substr(1, close - 1);
    if (close + 1 == place.size()) {
      colon = std::string_view::npos;
    }
  } else {
    result.name = place.substr(0, colon);
  }
  uint32_t usual = 80;
  if (result.isSecure) {
    usual = 443;
  }
  result.port = usual;
  if (colon != std::string_view::npos && colon + 1 < place.size()) {
    size_t port = 0;
    if (!parseLength(place.substr(colon + 1), port) || port == 0 || port > 65535) {
      return false;
    }
    result.port = static_cast<uint32_t>(port);
  }
  for (char &character : result.name) {
    character = lower(character);
  }
  result.host = result.name;
  if (place.starts_with("[")) {
    result.host = "[" + result.name + "]";
  }
  if (result.port != usual) {
    result.host += ":" + std::to_string(result.port);
  }
  return !result.name.empty();
}

std::string originOf(const Url &address) {
  if (address.isSecure) {
    return "https://" + address.host;
  }
  return "http://" + address.host;
}

bool isAlive(Stream &stream) {
  int64_t count = fillInput(stream);
  clearFailure();
  return count == StreamWaits;
}

}

extern "C" {

int32_t mero_parse_head(uint64_t stream, int32_t isResponse) {
  return parseHead(streamOf(stream), isResponse != 0);
}

int32_t mero_parse_body(uint64_t stream, double limit, int32_t hasNone) {
  return parseBody(streamOf(stream), static_cast<size_t>(limit), hasNone != 0);
}

void mero_finish_message(uint64_t handle) {
  Stream &stream = streamOf(handle);
  stream.input.consume(std::min(stream.message.scanned, stream.input.size()));
  stream.message.scanned = 0;
}

int32_t mero_is_kept(uint64_t handle) {
  if (streamOf(handle).message.isKept) {
    return 1;
  }
  return 0;
}

Text mero_message_method(uint64_t handle) {
  const Stream &stream = streamOf(handle);
  return viewText(sliceOf(stream, stream.message.method, stream.message.methodLength));
}

Text mero_message_target(uint64_t handle) {
  const Stream &stream = streamOf(handle);
  return viewText(sliceOf(stream, stream.message.target, stream.message.targetLength));
}

Text mero_message_path(uint64_t handle) {
  const Stream &stream = streamOf(handle);
  std::string_view target = sliceOf(stream, stream.message.target, stream.message.targetLength);
  size_t scheme = target.find("://");
  if (target[0] != '/' && scheme != std::string_view::npos) {
    size_t slash = target.find('/', scheme + 3);
    if (slash == std::string_view::npos) {
      return staticText("/");
    }
    target.remove_prefix(slash);
  }
  return viewText(target.substr(0, target.find('?')));
}

Text mero_message_query(uint64_t handle) {
  const Stream &stream = streamOf(handle);
  std::string_view target = sliceOf(stream, stream.message.target, stream.message.targetLength);
  size_t mark = target.find('?');
  if (mark == std::string_view::npos) {
    return {"", 0};
  }
  return viewText(target.substr(mark + 1));
}

Text mero_message_body(uint64_t handle) {
  const Stream &stream = streamOf(handle);
  return viewText({stream.input.begin() + stream.message.bodyStart, stream.message.bodyLength});
}

int32_t mero_message_status(uint64_t handle) {
  return streamOf(handle).message.status;
}

int32_t mero_header_count(uint64_t handle) {
  return static_cast<int32_t>(streamOf(handle).message.headers.size());
}

Text mero_header_name(uint64_t handle, int32_t index) {
  const Stream &stream = streamOf(handle);
  const Header &header = stream.message.headers[static_cast<size_t>(index)];
  return viewText(sliceOf(stream, header.name, header.nameLength));
}

Text mero_header_value(uint64_t handle, int32_t index) {
  const Stream &stream = streamOf(handle);
  const Header &header = stream.message.headers[static_cast<size_t>(index)];
  return viewText(sliceOf(stream, header.value, header.valueLength));
}

int32_t mero_find_header(uint64_t handle, const char *name, int64_t length, int32_t from) {
  const Stream &stream = streamOf(handle);
  std::string_view wanted(name, static_cast<size_t>(length));
  for (size_t index = static_cast<size_t>(from); index < stream.message.headers.size(); index++) {
    const Header &header = stream.message.headers[index];
    if (isSame(sliceOf(stream, header.name, header.nameLength), wanted)) {
      return static_cast<int32_t>(index);
    }
  }
  return -1;
}

int32_t mero_same_name(const char *left, int64_t leftLength, const char *right, int64_t rightLength) {
  if (isSame({left, static_cast<size_t>(leftLength)}, {right, static_cast<size_t>(rightLength)})) {
    return 1;
  }
  return 0;
}

int32_t mero_is_header(const char *name, int64_t nameLength, const char *value, int64_t valueLength) {
  if (isToken({name, static_cast<size_t>(nameLength)}) && isValue({value, static_cast<size_t>(valueLength)})) {
    return 1;
  }
  return 0;
}

int32_t mero_is_target(const char *data, int64_t length) {
  for (int64_t index = 0; index < length; index++) {
    auto code = static_cast<unsigned char>(data[index]);
    if (code <= 32 || code == 127) {
      return 0;
    }
  }
  return 1;
}

void mero_add_output(uint64_t handle, const char *data, int64_t length) {
  streamOf(handle).output.append(data, static_cast<size_t>(length));
}

void mero_add_header(uint64_t handle, const char *name, int64_t nameLength, const char *value, int64_t valueLength) {
  Buffer &output = streamOf(handle).output;
  output.append(name, static_cast<size_t>(nameLength));
  output.append(": ");
  output.append(value, static_cast<size_t>(valueLength));
  output.append("\r\n");
}

void mero_add_length(uint64_t handle, double length) {
  Buffer &output = streamOf(handle).output;
  output.append("content-length: ");
  appendNumber(output, static_cast<size_t>(length));
  output.append("\r\n");
}

void mero_add_status(uint64_t handle, int32_t status, int32_t isKept) {
  Buffer &output = streamOf(handle).output;
  if (status == 200) {
    output.append("HTTP/1.1 200 OK\r\n");
  } else {
    output.append("HTTP/1.1 ");
    appendNumber(output, static_cast<size_t>(status));
    output.append(" ");
    output.append(reasonOf(status));
    output.append("\r\n");
  }
  output.append(dateHeader());
  if (isKept == 0) {
    output.append("connection: close\r\n");
  }
}

int32_t mero_has_input(uint64_t handle) {
  const Stream &stream = streamOf(handle);
  if (stream.input.size() > 0 && stream.output.size() < 65536) {
    return 1;
  }
  return 0;
}

Text mero_find_parameter(const char *data, int64_t length, const char *name, int64_t nameLength) {
  clearFailure();
  std::string_view query(data, static_cast<size_t>(length));
  std::string_view wanted(name, static_cast<size_t>(nameLength));
  auto decode = [](std::string_view text) {
    std::string result;
    auto digit = [](char character) {
      char known = lower(character);
      if (known >= '0' && known <= '9') {
        return known - '0';
      }
      if (known >= 'a' && known <= 'f') {
        return known - 'a' + 10;
      }
      return -1;
    };
    for (size_t index = 0; index < text.size(); index++) {
      if (text[index] == '+') {
        result += ' ';
      } else if (text[index] == '%' && index + 2 < text.size() && digit(text[index + 1]) >= 0 &&
                 digit(text[index + 2]) >= 0) {
        result += static_cast<char>(digit(text[index + 1]) * 16 + digit(text[index + 2]));
        index += 2;
      } else {
        result += text[index];
      }
    }
    return result;
  };
  while (!query.empty()) {
    size_t end = query.find('&');
    std::string_view part = query.substr(0, end);
    size_t equals = part.find('=');
    if (decode(part.substr(0, equals)) == wanted) {
      if (equals == std::string_view::npos) {
        return {"", 0};
      }
      return copyText(decode(part.substr(equals + 1)));
    }
    if (end == std::string_view::npos) {
      break;
    }
    query.remove_prefix(end + 1);
  }
  setFailure(ENOENT);
  return {"", 0};
}

uint64_t mero_create_worker() {
  return reinterpret_cast<uintptr_t>(new Worker());
}

void mero_free_worker(uint64_t handle) {
  delete &workerOf(handle);
}

int32_t mero_choose_worker(const uint64_t *workers, int64_t count) {
  int64_t chosen = 0;
  for (int64_t index = 1; index < count; index++) {
    if (workerOf(workers[index]).load.load() < workerOf(workers[chosen]).load.load()) {
      chosen = index;
    }
  }
  return static_cast<int32_t>(chosen);
}

void mero_give_stream(uint64_t handle, uint64_t stream) {
  Worker &worker = workerOf(handle);
  worker.load++;
  std::lock_guard<Lock> lock(worker.guard);
  releaseClock(worker.clock);
  worker.waiting.push_back(&streamOf(stream));
  wakeWorker(worker);
}

uint64_t mero_take_stream(uint64_t handle) {
  Worker &worker = workerOf(handle);
  std::lock_guard<Lock> lock(worker.guard);
  acquireClock(worker.clock);
  if (worker.waiting.empty()) {
    return 0;
  }
  Stream *stream = worker.waiting.front();
  worker.waiting.pop_front();
  return handleOf(stream);
}

int32_t mero_await_worker(uint64_t handle) {
  Worker &worker = workerOf(handle);
  std::lock_guard<Lock> lock(worker.guard);
  if (!worker.waiting.empty() || worker.isClosing) {
    return 0;
  }
  beginJob();
  worker.loop = currentLoop();
  worker.task = currentTask();
  return 1;
}

void mero_close_worker(uint64_t handle) {
  Worker &worker = workerOf(handle);
  std::lock_guard<Lock> lock(worker.guard);
  worker.isClosing = true;
  wakeWorker(worker);
}

int32_t mero_is_busy(const uint64_t *workers, int64_t count) {
  for (int64_t index = 0; index < count; index++) {
    if (workerOf(workers[index]).load > 0) {
      return 1;
    }
  }
  return 0;
}

int32_t mero_is_closing(uint64_t handle) {
  if (workerOf(handle).isClosing) {
    return 1;
  }
  return 0;
}

void mero_enter_idle(uint64_t handle, uint64_t stream) {
  Worker &worker = workerOf(handle);
  Stream &entry = streamOf(stream);
  if (entry.idleIndex == -1) {
    entry.idleIndex = static_cast<int64_t>(worker.idle.size());
    worker.idle.push_back(&entry);
  }
}

void mero_leave_idle(uint64_t handle, uint64_t stream) {
  Worker &worker = workerOf(handle);
  Stream &entry = streamOf(stream);
  if (entry.idleIndex != -1) {
    Stream *moved = worker.idle.back();
    worker.idle.pop_back();
    if (moved != &entry) {
      worker.idle[static_cast<size_t>(entry.idleIndex)] = moved;
      moved->idleIndex = entry.idleIndex;
    }
    entry.idleIndex = -1;
  }
}

void mero_cancel_stream(uint64_t handle) {
  interruptWatch(reinterpret_cast<Stream *>(handle)->watch, SignalCancelled);
}

Text mero_status_text(int32_t status) {
  std::string_view text = reasonOf(status);
  return {text.data(), static_cast<int64_t>(text.size())};
}

void mero_wake_idle(uint64_t handle) {
  for (Stream *stream : workerOf(handle).idle) {
    interruptWatch(stream->watch, SignalCancelled);
  }
}

void mero_finish_stream(uint64_t handle) {
  workerOf(handle).load--;
}

void mero_keep_stream(uint64_t handle, const char *key, int64_t length) {
  Stream &stream = streamOf(handle);
  if (pool.count >= poolLimit || stream.input.size() > 0) {
    destroyStream(stream);
    return;
  }
  pool.count++;
  pool.idle[std::string(key, static_cast<size_t>(length))].push_back(&stream);
}

uint64_t mero_reuse_stream(const char *key, int64_t length) {
  auto entry = pool.idle.find(std::string(key, static_cast<size_t>(length)));
  if (entry == pool.idle.end()) {
    return 0;
  }
  while (!entry->second.empty()) {
    Stream *stream = entry->second.back();
    entry->second.pop_back();
    pool.count--;
    if (isAlive(*stream)) {
      return handleOf(stream);
    }
    destroyStream(*stream);
  }
  pool.idle.erase(entry);
  return 0;
}

int32_t mero_parse_url(const char *text, int64_t length) {
  if (readUrl({text, static_cast<size_t>(length)}, url)) {
    return 1;
  }
  return 0;
}

Text mero_url_host() {
  return copyText(url.host);
}

Text mero_url_name() {
  return copyText(url.name);
}

Text mero_url_target() {
  return copyText(url.target);
}

Text mero_url_key() {
  return copyText(originOf(url));
}

double mero_url_port() {
  return url.port;
}

int32_t mero_url_is_secure() {
  if (url.isSecure) {
    return 1;
  }
  return 0;
}

Text mero_join_url(const char *base, int64_t baseLength, const char *target, int64_t length) {
  std::string_view next(target, static_cast<size_t>(length));
  Url known;
  if (next.find("://") != std::string_view::npos || !readUrl({base, static_cast<size_t>(baseLength)}, known)) {
    return copyText(next);
  }
  if (next.starts_with("//")) {
    std::string origin = originOf(known);
    return copyText(origin.substr(0, origin.find(':') + 1) + std::string(next));
  }
  if (next.starts_with("/")) {
    return copyText(originOf(known) + std::string(next));
  }
  std::string path = known.target.substr(0, known.target.find('?'));
  if (next.starts_with("?")) {
    return copyText(originOf(known) + path + std::string(next));
  }
  return copyText(originOf(known) + path.substr(0, path.rfind('/') + 1) + std::string(next));
}

int32_t mero_same_origin(const char *left, int64_t leftLength, const char *right, int64_t rightLength) {
  Url one;
  Url two;
  if (readUrl({left, static_cast<size_t>(leftLength)}, one) && readUrl({right, static_cast<size_t>(rightLength)}, two) &&
      originOf(one) == originOf(two)) {
    return 1;
  }
  return 0;
}

}

#endif
