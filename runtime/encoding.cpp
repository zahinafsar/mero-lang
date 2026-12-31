#include "memory.hpp"
#include "system.hpp"

#ifndef __wasm__

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <string>
#include <vector>

using namespace trust;

namespace {

constexpr const char *plainDigits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
constexpr const char *linkDigits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

int hexDigit(char character) {
  if (character >= '0' && character <= '9') {
    return character - '0';
  }
  character = static_cast<char>(character | 32);
  if (character >= 'a' && character <= 'f') {
    return character - 'a' + 10;
  }
  return -1;
}

int baseDigit(char character) {
  if (character >= 'A' && character <= 'Z') {
    return character - 'A';
  }
  if (character >= 'a' && character <= 'z') {
    return character - 'a' + 26;
  }
  if (character >= '0' && character <= '9') {
    return character - '0' + 52;
  }
  if (character == '+' || character == '-') {
    return 62;
  }
  if (character == '/' || character == '_') {
    return 63;
  }
  return -1;
}

Array *bytesFrom(const std::vector<unsigned char> &bytes) {
  Array *array = createArray(static_cast<int64_t>(bytes.size()), 1, false, librarySite());
  if (!bytes.empty()) {
    std::memcpy(array->data, bytes.data(), bytes.size());
  }
  return array;
}

}

extern "C" {

Array *trust_text_bytes(const char *data, int64_t length) {
  Array *array = createArray(length, 1, false, librarySite());
  if (length > 0) {
    std::memcpy(array->data, data, static_cast<size_t>(length));
  }
  return array;
}

Text trust_bytes_text(const unsigned char *data, int64_t length) {
  return copyText({reinterpret_cast<const char *>(data), static_cast<size_t>(length)});
}

Text trust_encode_hex(const unsigned char *data, int64_t length) {
  std::string text;
  text.reserve(static_cast<size_t>(length) * 2);
  for (int64_t index = 0; index < length; index++) {
    text += "0123456789abcdef"[data[index] >> 4];
    text += "0123456789abcdef"[data[index] & 15];
  }
  return copyText(text);
}

Array *trust_decode_hex(const char *data, int64_t length) {
  clearFailure();
  std::vector<unsigned char> bytes;
  bytes.reserve(static_cast<size_t>(length / 2));
  for (int64_t index = 0; index + 1 < length; index += 2) {
    int high = hexDigit(data[index]);
    int low = hexDigit(data[index + 1]);
    if (high < 0 || low < 0) {
      setFailure(EINVAL);
      break;
    }
    bytes.push_back(static_cast<unsigned char>(high * 16 + low));
  }
  if (length % 2 != 0) {
    setFailure(EINVAL);
  }
  return bytesFrom(bytes);
}

Text trust_encode_base(const unsigned char *data, int64_t length, int32_t forLinks) {
  const char *digits = plainDigits;
  if (forLinks != 0) {
    digits = linkDigits;
  }
  std::string text;
  text.reserve(static_cast<size_t>(length / 3 * 4 + 4));
  for (int64_t index = 0; index < length; index += 3) {
    uint32_t group = static_cast<uint32_t>(data[index]) << 16;
    if (index + 1 < length) {
      group |= static_cast<uint32_t>(data[index + 1]) << 8;
    }
    if (index + 2 < length) {
      group |= data[index + 2];
    }
    int64_t used = std::min<int64_t>(length - index, 3) + 1;
    for (int64_t part = 0; part < 4; part++) {
      if (part < used) {
        text += digits[(group >> (18 - part * 6)) & 63];
      } else if (forLinks == 0) {
        text += '=';
      }
    }
  }
  return copyText(text);
}

Array *trust_decode_base(const char *data, int64_t length) {
  clearFailure();
  while (length > 0 && data[length - 1] == '=') {
    length--;
  }
  std::vector<unsigned char> bytes;
  bytes.reserve(static_cast<size_t>(length / 4 * 3 + 3));
  uint32_t group = 0;
  int bits = 0;
  for (int64_t index = 0; index < length; index++) {
    int digit = baseDigit(data[index]);
    if (digit < 0) {
      setFailure(EINVAL);
      return bytesFrom(bytes);
    }
    group = (group << 6) | static_cast<uint32_t>(digit);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      bytes.push_back(static_cast<unsigned char>(group >> bits));
      group &= (1u << bits) - 1;
    }
  }
  if (length % 4 == 1 || group != 0) {
    setFailure(EINVAL);
  }
  return bytesFrom(bytes);
}

}

#endif
