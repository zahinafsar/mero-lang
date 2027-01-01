#pragma once

#include <cstddef>
#include <cstdint>

namespace mero {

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

struct Frame {
  Frame *parent;
  const char *name;
  uint64_t place;
  Frame **newest;
};

struct Context {
  Allocator *allocator;
  Site caller;
  int32_t permanentDepth;
  Frame *frames;
};

extern Context mainContext;
extern bool isThreaded;

Context &threadContext();

inline Context &currentContext() {
  if (!isThreaded) [[likely]] {
    return mainContext;
  }
  return threadContext();
}

constexpr int64_t maximumLength = (int64_t(1) << 30) - 1;

[[noreturn]] void fail(const char *message, Site site);
[[noreturn]] void fail(const char *message, Site site, const char *detail, Site origin);
Site librarySite();
Site settleSite(Site site);
bool isDebugging();
extern void (*flushFiles)();
[[noreturn]] void endProcess(int code);
uint64_t blockOf(const void *memory);
void watchStack();
void unwatchStack();
Text lendText(const char *data, int64_t length);
void reclaimText(Text text);
char *allocateText(int64_t length, Site site);
Array *createArray(int64_t length, int64_t elementSize, bool isZeroed, Site site);
Array *createArrayIn(size_t headerSize, int64_t length, int64_t elementSize, bool isZeroed, Site site);
Array *createArrayWithText(int64_t length, int64_t elementSize, const char *text, int64_t textLength, Site site);

}

extern "C" void mero_check_race(const void *memory, int32_t isWrite, int32_t line, int32_t column);
