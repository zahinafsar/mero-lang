#pragma once

#include <cstddef>
#include <cstdint>

namespace trust {

struct Site {
  int32_t line = 0;
  int32_t column = 0;
};

struct Text {
  const char *data;
  int64_t length;
};

struct Allocator;

struct Array {
  char *data;
  int64_t length;
  int64_t capacity;
  Allocator *allocator;
};

constexpr int64_t maximumLength = (int64_t(1) << 30) - 1;

[[noreturn]] void fail(const char *message, Site site);
[[noreturn]] void fail(const char *message, Site site, const char *detail, Site origin);
Site librarySite();
Text lendText(const char *data, int64_t length);
void reclaimText(Text text);
char *allocateText(int64_t length, Site site);
Array *createArray(int64_t length, int64_t elementSize, bool isZeroed, Site site);

}
