#pragma once

#include "memory.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace mero {

constexpr int64_t byteMask = 0xFFFFFFFF;

inline int64_t bytesOf(int64_t packed) {
  return packed & byteMask;
}

inline int64_t excessOf(int64_t packed) {
  return static_cast<int64_t>(static_cast<uint64_t>(packed) >> 32);
}

inline int64_t unitsOf(int64_t packed) {
  return bytesOf(packed) - excessOf(packed);
}

inline std::string_view plainView(Text text) {
  return {text.data, static_cast<size_t>(bytesOf(text.length))};
}

int64_t excessIn(const char *data, int64_t bytes);
bool isPlainText(const char *data, int64_t bytes);
int64_t countUnits(const char *data, int64_t bytes);
int64_t findUnit(const char *data, int64_t packed, int64_t unit);
Text packText(Text text);
Text packPart(Text part, int64_t whole);
std::string foldName(std::string_view text);
std::string_view trimStart(std::string_view text);
std::string_view trimEnd(std::string_view text);

}
