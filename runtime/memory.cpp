#include "memory.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

#ifndef __wasm__
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#endif

namespace trust {

struct Chunk {
  Chunk *previous;
  size_t size;
};

struct Box {
  int64_t count;
};

struct Closure {
  Allocator *allocator;
  Closure *previous;
  Closure *next;
  int64_t boxCount;
};

struct Allocator {
  bool isArena = false;
  Closure *closures = nullptr;
  Chunk *chunk = nullptr;
  char *cursor = nullptr;
  char *end = nullptr;
  std::vector<void *> *tracked = nullptr;
};

namespace {

struct Block {
  size_t size;
  Site site;
  Allocator *owner;
  bool isPart;
  bool isFreed;
  Site freedAt;
  bool isCallback = false;
  bool isPermanent = false;
};

constexpr size_t cacheSize = 1024;
constexpr size_t quarantineBytes = size_t(64) << 20;
constexpr size_t quarantineBlocks = 200000;
constexpr size_t firstChunk = size_t(64) << 10;
constexpr size_t largestChunk = size_t(16) << 20;

struct Tracker {
  std::map<uintptr_t, Block> blocks;
  std::deque<uintptr_t> quarantine;
  size_t quarantined = 0;
  uint64_t generation = 1;
  struct {
    uintptr_t address;
    uint64_t generation;
  } cache[cacheSize] = {};
};

const char *const *sourcePaths = nullptr;
const int32_t *sourceLines = nullptr;
int32_t sourceCount = 0;

int32_t fileOf(int32_t line) {
  int32_t file = 0;
  while (file + 1 < sourceCount && sourceLines[file + 1] <= line) {
    file++;
  }
  return file;
}

bool isBuiltIn(int32_t line) {
  return sourceCount > 0 && sourcePaths[fileOf(line)][0] == '<';
}

Site callerSite;
int permanentDepth = 0;

Site settle(Site site) {
  if (callerSite.line != 0 && (site.line == 0 || isBuiltIn(site.line))) {
    return callerSite;
  }
  return site;
}

bool isLibraryStart(Site site) {
  return callerSite.line == 0 && (site.line == 0 || std::strncmp(sourcePaths[fileOf(site.line)], "<trust:", 7) == 0);
}

void printSite(const char *detail, Site site) {
  if (site.line == 0) {
    return;
  }
  int32_t file = fileOf(site.line);
  if (detail != nullptr) {
    std::fprintf(stderr, "  %s at ", detail);
  } else {
    std::fprintf(stderr, "  at ");
  }
  std::fprintf(stderr, "%s:%d:%d\n", sourcePaths[file], site.line - sourceLines[file] + 1, site.column);
}
Tracker *tracker = nullptr;
Allocator general;
Allocator *current = &general;

size_t bytesFor(int64_t count, int64_t elementSize, Site site) {
  size_t size = 0;
  if (__builtin_mul_overflow(count, elementSize, &size)) {
    fail("out of memory", site);
  }
  return size;
}

void *requireMemory(void *memory, Site site) {
  if (memory == nullptr) {
    fail("out of memory", site);
  }
  return memory;
}

Block *findBlock(uintptr_t address) {
  auto next = tracker->blocks.upper_bound(address);
  if (next == tracker->blocks.begin()) {
    return nullptr;
  }
  auto entry = std::prev(next);
  if (address >= entry->first + entry->second.size) {
    return nullptr;
  }
  return &entry->second;
}

void *trackedAllocate(size_t size, Allocator *owner, bool isPart, Site site) {
  bool isPermanent = permanentDepth > 0 || isLibraryStart(site);
  site = settle(site);
  size_t reserved = size;
  if (reserved == 0) {
    reserved = 1;
  }
  void *memory = requireMemory(std::malloc(reserved), site);
  std::memset(memory, 0xAA, reserved);
  tracker->blocks[reinterpret_cast<uintptr_t>(memory)] = {reserved,       site,  owner, isPart || isPermanent, false, {}, false, isPermanent};
  return memory;
}

void evict() {
  while (tracker->quarantined > quarantineBytes || tracker->quarantine.size() > quarantineBlocks) {
    uintptr_t address = tracker->quarantine.front();
    tracker->quarantine.pop_front();
    auto entry = tracker->blocks.find(address);
    tracker->quarantined -= entry->second.size;
    tracker->blocks.erase(entry);
    std::free(reinterpret_cast<void *>(address));
  }
}

void trackedRelease(void *memory, Site site) {
  uintptr_t address = reinterpret_cast<uintptr_t>(memory);
  Block &block = tracker->blocks.at(address);
  std::memset(memory, 0xAA, block.size);
  block.isFreed = true;
  block.freedAt = settle(site);
  tracker->quarantine.push_back(address);
  tracker->quarantined += block.size;
  tracker->generation++;
  evict();
}

void checkLive(const void *memory, Site site) {
  uintptr_t address = reinterpret_cast<uintptr_t>(memory);
  auto &slot = tracker->cache[(address >> 4) % cacheSize];
  if (slot.address == address && slot.generation == tracker->generation) {
    return;
  }
  const Block *block = findBlock(address);
  if (block != nullptr && block->isFreed) {
    fail("use after free", site, "freed", block->freedAt);
  }
  slot = {address, tracker->generation};
}

void requireOwned(const void *memory, size_t size, Site site) {
  auto entry = tracker->blocks.find(reinterpret_cast<uintptr_t>(memory));
  if (entry == tracker->blocks.end()) {
    const Block *block = findBlock(reinterpret_cast<uintptr_t>(memory));
    if (block != nullptr && block->isFreed) {
      fail("use after free", site, "freed", block->freedAt);
    }
    fail("this does not own any memory, so it cannot be freed", site);
  }
  if (entry->second.isFreed) {
    fail("double free", site, "first freed", entry->second.freedAt);
  }
  if (entry->second.isPermanent || (size != 0 && size != entry->second.size)) {
    fail("this does not own any memory, so it cannot be freed", site);
  }
}

void *arenaAllocate(Allocator &arena, size_t size, Site site) {
  size = (size + 7) & ~size_t(7);
  if (size > static_cast<size_t>(arena.end - arena.cursor)) {
    size_t chunkSize = firstChunk;
    if (arena.chunk != nullptr) {
      chunkSize = arena.chunk->size * 2;
    }
    if (chunkSize > largestChunk) {
      chunkSize = largestChunk;
    }
    if (chunkSize < size) {
      chunkSize = size;
    }
    auto *chunk = static_cast<Chunk *>(requireMemory(std::malloc(sizeof(Chunk) + chunkSize), site));
    *chunk = {arena.chunk, chunkSize};
    arena.chunk = chunk;
    arena.cursor = reinterpret_cast<char *>(chunk + 1);
    arena.end = arena.cursor + chunkSize;
  }
  void *memory = arena.cursor;
  arena.cursor += size;
  return memory;
}

void *allocate(Allocator &allocator, size_t size, bool isPart, Site site) {
  if (tracker != nullptr) {
    void *memory = trackedAllocate(size, &allocator, isPart, site);
    if (allocator.isArena) {
      allocator.tracked->push_back(memory);
    }
    return memory;
  }
  if (allocator.isArena) {
    return arenaAllocate(allocator, size, site);
  }
  return requireMemory(std::malloc(size), site);
}

void release(Allocator &allocator, void *memory, Site site) {
  if (memory == nullptr) {
    return;
  }
  if (tracker != nullptr) {
    trackedRelease(memory, site);
  } else if (!allocator.isArena) {
    std::free(memory);
  }
}

void *grow(Allocator &allocator, void *memory, size_t oldSize, size_t newSize, Site site) {
  if (tracker == nullptr && !allocator.isArena) {
    return requireMemory(std::realloc(memory, newSize), site);
  }
  if (tracker == nullptr && memory != nullptr && static_cast<char *>(memory) + oldSize == allocator.cursor &&
      newSize - oldSize <= static_cast<size_t>(allocator.end - allocator.cursor)) {
    allocator.cursor += newSize - oldSize;
    return memory;
  }
  void *replacement = allocate(allocator, newSize, true, site);
  if (oldSize > 0) {
    std::memcpy(replacement, memory, oldSize);
  }
  release(allocator, memory, site);
  return replacement;
}

void requireLiveAllocator(const Allocator *allocator, Site site) {
  if (tracker != nullptr) {
    checkLive(allocator, site);
  }
}

void requireArena(const Allocator *allocator, Site site) {
  if (allocator == &general) {
    fail("only an arena can be freed or reset", site);
  }
}

void releaseBox(Box *box, Site site) {
  box->count--;
  if (box->count == 0) {
    release(general, box, site);
  }
}

void releaseBoxes(Closure &closure, Site site) {
  Box **boxes = reinterpret_cast<Box **>(&closure + 1);
  for (int64_t index = 0; index < closure.boxCount; index++) {
    releaseBox(boxes[index], site);
  }
}

void emptyArena(Allocator &arena, bool keepsChunk, Site site) {
  for (Closure *closure = arena.closures; closure != nullptr; closure = closure->next) {
    releaseBoxes(*closure, site);
  }
  arena.closures = nullptr;
  if (tracker != nullptr) {
    for (void *memory : *arena.tracked) {
      auto entry = tracker->blocks.find(reinterpret_cast<uintptr_t>(memory));
      if (entry != tracker->blocks.end() && entry->second.owner == &arena && !entry->second.isFreed) {
        trackedRelease(memory, site);
      }
    }
    arena.tracked->clear();
    return;
  }
  Chunk *chunk = arena.chunk;
  if (keepsChunk && chunk != nullptr) {
    Chunk *kept = chunk;
    chunk = kept->previous;
    kept->previous = nullptr;
    arena.cursor = reinterpret_cast<char *>(kept + 1);
  }
  while (chunk != nullptr) {
    Chunk *previous = chunk->previous;
    std::free(chunk);
    chunk = previous;
  }
}

#ifdef __wasm__

void watchFaults() {}

#else

uintptr_t stackLow = 0;
uintptr_t stackHigh = 0;

void onFault(int, siginfo_t *information, void *) {
  uintptr_t address = reinterpret_cast<uintptr_t>(information->si_addr);
  std::fflush(stdout);
  if (address >= stackLow && address < stackHigh) {
    static const char message[] = "panic: stack overflow\n";
    write(STDERR_FILENO, message, sizeof(message) - 1);
  } else {
    static const char message[] = "panic: invalid memory access\n";
    write(STDERR_FILENO, message, sizeof(message) - 1);
  }
  _exit(1);
}

void watchFaults() {
  static char handlerStack[64 * 1024];
  pthread_t thread = pthread_self();
  stackHigh = reinterpret_cast<uintptr_t>(pthread_get_stackaddr_np(thread));
  stackLow = stackHigh - pthread_get_stacksize_np(thread) - (size_t(2) << 20);

  stack_t stack = {};
  stack.ss_sp = handlerStack;
  stack.ss_size = sizeof(handlerStack);
  sigaltstack(&stack, nullptr);

  struct sigaction action = {};
  action.sa_sigaction = onFault;
  action.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigemptyset(&action.sa_mask);
  sigaction(SIGSEGV, &action, nullptr);
  sigaction(SIGBUS, &action, nullptr);
}

#endif

}

void fail(const char *message, Site site) {
  std::fflush(stdout);
  std::fprintf(stderr, "panic: %s\n", message);
  printSite(nullptr, settle(site));
  std::exit(1);
}

void fail(const char *message, Site site, const char *detail, Site origin) {
  std::fflush(stdout);
  std::fprintf(stderr, "panic: %s\n", message);
  printSite(nullptr, settle(site));
  printSite(detail, origin);
  std::exit(1);
}

Site librarySite() {
  return callerSite;
}

Text lendText(const char *data, int64_t length) {
  if (tracker == nullptr || length == 0) {
    return {data, length};
  }
  void *copy = trackedAllocate(static_cast<size_t>(length), &general, true, callerSite);
  std::memcpy(copy, data, static_cast<size_t>(length));
  return {static_cast<const char *>(copy), length};
}

void reclaimText(Text text) {
  if (tracker != nullptr && text.length > 0) {
    trackedRelease(const_cast<char *>(text.data), callerSite);
  }
}

char *allocateText(int64_t length, Site site) {
  requireLiveAllocator(current, site);
  return static_cast<char *>(allocate(*current, static_cast<size_t>(length), false, site));
}

Array *createArray(int64_t length, int64_t elementSize, bool isZeroed, Site site) {
  requireLiveAllocator(current, site);
  auto *array = static_cast<Array *>(allocate(*current, sizeof(Array), false, site));
  size_t size = bytesFor(length, elementSize, site);
  *array = {nullptr, length, length, current};
  if (size == 0) {
    return array;
  }
  if (isZeroed && tracker == nullptr && !current->isArena) {
    array->data = static_cast<char *>(requireMemory(std::calloc(size, 1), site));
    return array;
  }
  array->data = static_cast<char *>(allocate(*current, size, true, site));
  if (isZeroed) {
    std::memset(array->data, 0, size);
  }
  return array;
}

}

using namespace trust;

extern "C" {

void trust_start(int32_t isDebug, const char *const *paths, const int32_t *lines, int32_t count) {
  sourcePaths = paths;
  sourceLines = lines;
  sourceCount = count;
  if (isDebug != 0) {
    tracker = new Tracker();
  }
  watchFaults();
}

void trust_finish() {
  if (tracker == nullptr) {
    return;
  }
  std::map<std::pair<int32_t, int32_t>, size_t> leaks;
  for (const auto &[address, block] : tracker->blocks) {
    if (!block.isFreed && !block.isPart && block.owner == &general) {
      leaks[{block.site.line, block.site.column}]++;
    }
  }
  bool hasOwn = false;
  for (const auto &[site, count] : leaks) {
    hasOwn = hasOwn || !isBuiltIn(site.first);
  }
  std::fflush(stdout);
  for (const auto &[site, count] : leaks) {
    if (hasOwn && isBuiltIn(site.first)) {
      continue;
    }
    const char *ending = " was";
    if (count > 1) {
      ending = "s were";
    }
    std::fprintf(stderr, "leak: %zu allocation%s never freed\n", count, ending);
    printSite(nullptr, {site.first, site.second});
  }
}

uint64_t trust_enter_library(int32_t line, int32_t column) {
  uint64_t previous = (static_cast<uint64_t>(static_cast<uint32_t>(callerSite.line)) << 32) |
                      static_cast<uint32_t>(callerSite.column);
  callerSite = {line, column};
  return previous;
}

void trust_leave_library(uint64_t previous) {
  callerSite = {static_cast<int32_t>(previous >> 32), static_cast<int32_t>(previous)};
}

int32_t trust_error_line(int32_t line) {
  if (callerSite.line != 0) {
    return callerSite.line;
  }
  return line;
}

int32_t trust_error_column(int32_t column) {
  if (callerSite.line != 0) {
    return callerSite.column;
  }
  return column;
}

void trust_check_memory(const void *memory, int32_t line, int32_t column) {
  checkLive(memory, {line, column});
}

[[noreturn]] void trust_panic(const char *message, int32_t line, int32_t column) {
  fail(message, {line, column});
}

[[noreturn]] void trust_panic_bounds(int64_t index, int64_t length, int32_t line, int32_t column) {
  char message[128];
  std::snprintf(message, sizeof(message), "index %lld is out of bounds for length %lld",
                static_cast<long long>(index), static_cast<long long>(length));
  fail(message, {line, column});
}

Allocator *trust_create_arena(int32_t line, int32_t column) {
  Site site = {line, column};
  void *memory = allocate(general, sizeof(Allocator), false, site);
  auto *arena = new (memory) Allocator();
  arena->isArena = true;
  if (tracker != nullptr) {
    arena->tracked = new std::vector<void *>();
  }
  return arena;
}

void trust_reset_arena(Allocator *arena, int32_t line, int32_t column) {
  Site site = {line, column};
  requireArena(arena, site);
  requireLiveAllocator(arena, site);
  emptyArena(*arena, true, site);
}

void trust_free_arena(Allocator *arena, int32_t line, int32_t column) {
  Site site = {line, column};
  requireArena(arena, site);
  if (tracker != nullptr) {
    requireOwned(arena, 0, site);
  }
  if (arena == current) {
    fail("this arena is still the current allocator", site);
  }
  emptyArena(*arena, false, site);
  delete arena->tracked;
  release(general, arena, site);
}

Allocator *trust_get_allocator() {
  return current;
}

Allocator *trust_set_allocator(Allocator *allocator, int32_t line, int32_t column) {
  requireLiveAllocator(allocator, {line, column});
  return std::exchange(current, allocator);
}

void trust_free_string(char *data, int64_t length, int32_t line, int32_t column) {
  if (length == 0) {
    return;
  }
  Site site = {line, column};
  if (tracker != nullptr) {
    requireOwned(data, static_cast<size_t>(length), site);
    if (findBlock(reinterpret_cast<uintptr_t>(data))->owner != current) {
      fail("this string belongs to another allocator", site);
    }
  }
  release(*current, data, site);
}

void trust_free_array(Array *array, int32_t line, int32_t column) {
  Site site = {line, column};
  if (tracker != nullptr) {
    requireOwned(array, 0, site);
  }
  Allocator &allocator = *array->allocator;
  release(allocator, array->data, site);
  release(allocator, array, site);
}

Array *trust_create_array(int64_t length, int64_t elementSize, int32_t line, int32_t column) {
  return createArray(length, elementSize, false, {line, column});
}

Array *trust_new_array(int64_t length, int64_t elementSize, int32_t line, int32_t column) {
  if (length < 0 || length > maximumLength) {
    fail("an array length must be between 0 and 1073741823", {line, column});
  }
  return createArray(length, elementSize, true, {line, column});
}

void trust_grow_array(Array *array, int64_t elementSize, int32_t line, int32_t column) {
  Site site = {line, column};
  requireLiveAllocator(array->allocator, site);
  if (array->capacity == maximumLength) {
    fail("this array is too long", site);
  }
  int64_t capacity = array->capacity * 2;
  if (capacity < 4) {
    capacity = 4;
  }
  if (capacity > maximumLength) {
    capacity = maximumLength;
  }
  array->data = static_cast<char *>(grow(*array->allocator, array->data,
                                         bytesFor(array->length, elementSize, site),
                                         bytesFor(capacity, elementSize, site), site));
  array->capacity = capacity;
}

void *trust_create_object(int64_t size, int32_t line, int32_t column) {
  Site site = {line, column};
  requireLiveAllocator(current, site);
  return allocate(*current, static_cast<size_t>(size), false, site);
}

void *trust_create_error(int64_t size, int32_t line, int32_t column) {
  return allocate(general, static_cast<size_t>(size), false, {line, column});
}

void trust_free_error(void *error, int32_t line, int32_t column) {
  release(general, error, {line, column});
}

void *trust_create_generator(int64_t size, int32_t line, int32_t column) {
  return trust_create_object(size, line, column);
}

uint64_t trust_hash_text(const char *data, int64_t length) {
  uint64_t hash = static_cast<uint64_t>(length) * 0x9E3779B97F4A7C15ull;
  uint64_t word = 0;
  while (length >= 8) {
    std::memcpy(&word, data, 8);
    hash = (hash ^ word) * 0xFF51AFD7ED558CCDull;
    hash ^= hash >> 32;
    data += 8;
    length -= 8;
  }
  if (length > 0) {
    word = 0;
    std::memcpy(&word, data, static_cast<size_t>(length));
    hash = (hash ^ word) * 0xFF51AFD7ED558CCDull;
    hash ^= hash >> 32;
  }
  hash *= 0xC4CEB9FE1A85EC53ull;
  return hash ^ (hash >> 32);
}

Text trust_copy_error_text(const char *data, int64_t length, int32_t line, int32_t column) {
  if (length == 0) {
    return {data, 0};
  }
  void *copy = allocate(general, static_cast<size_t>(length), true, {line, column});
  std::memcpy(copy, data, static_cast<size_t>(length));
  return {static_cast<const char *>(copy), length};
}

void trust_free_error_text(char *data, int64_t length, int32_t line, int32_t column) {
  if (length > 0) {
    release(general, data, {line, column});
  }
}

[[noreturn]] void trust_uncaught(const char *name, int64_t nameLength, const char *message, int64_t messageLength,
                                 int32_t line, int32_t column) {
  std::fflush(stdout);
  std::fprintf(stderr, "uncaught %.*s", static_cast<int>(nameLength), name);
  if (messageLength > 0) {
    std::fputs(": ", stderr);
    std::fwrite(message, 1, static_cast<size_t>(messageLength), stderr);
  }
  std::fputc('\n', stderr);
  printSite(nullptr, {line, column});
  std::exit(1);
}

void trust_check_owned(const void *object, int32_t line, int32_t column) {
  requireOwned(object, 0, {line, column});
}

void trust_free_object(void *object, int32_t line, int32_t column) {
  Site site = {line, column};
  if (tracker != nullptr) {
    requireOwned(object, 0, site);
    if (findBlock(reinterpret_cast<uintptr_t>(object))->owner != current) {
      fail("this object belongs to another allocator", site);
    }
  }
  release(*current, object, site);
}

Box *trust_create_box(int64_t size, int32_t line, int32_t column) {
  auto *box = static_cast<Box *>(allocate(general, static_cast<size_t>(size), true, {line, column}));
  box->count = 1;
  return box;
}

void trust_release_box(Box *box, int32_t line, int32_t column) {
  releaseBox(box, {line, column});
}

Closure *trust_create_closure(int64_t size, int64_t boxCount, int32_t line, int32_t column) {
  Site site = {line, column};
  requireLiveAllocator(current, site);
  auto *closure = static_cast<Closure *>(allocate(*current, static_cast<size_t>(size), false, site));
  *closure = {current, nullptr, nullptr, boxCount};
  if (current->isArena && boxCount > 0) {
    closure->next = current->closures;
    if (closure->next != nullptr) {
      closure->next->previous = closure;
    }
    current->closures = closure;
  }
  return closure;
}

void trust_free_closure(Closure *closure, int32_t line, int32_t column) {
  if (closure == nullptr) {
    return;
  }
  Site site = {line, column};
  if (tracker != nullptr) {
    requireOwned(closure, 0, site);
    const Block *block = findBlock(reinterpret_cast<uintptr_t>(closure));
    if (block->isCallback) {
      fail("this function belongs to the call it was passed to, so it cannot be freed", site, "created", block->site);
    }
  }
  releaseBoxes(*closure, site);
  Allocator &allocator = *closure->allocator;
  if (allocator.isArena && closure->boxCount > 0) {
    if (closure->previous != nullptr) {
      closure->previous->next = closure->next;
    } else {
      allocator.closures = closure->next;
    }
    if (closure->next != nullptr) {
      closure->next->previous = closure->previous;
    }
  }
  release(allocator, closure, site);
}

void *trust_create_callback(int64_t size, int32_t line, int32_t column) {
  void *memory = allocate(general, static_cast<size_t>(size), true, {line, column});
  tracker->blocks.at(reinterpret_cast<uintptr_t>(memory)).isCallback = true;
  return memory;
}

void trust_end_callback(void *memory, int32_t line, int32_t column) {
  release(general, memory, {line, column});
}

void trust_check_closure(const void *closure, int32_t line, int32_t column) {
  if (closure == nullptr) {
    return;
  }
  Site site = {line, column};
  const Block *block = findBlock(reinterpret_cast<uintptr_t>(closure));
  if (block != nullptr && block->isFreed && block->isCallback) {
    fail("this function was only valid during the call it was passed to", site, "created", block->site);
  }
  checkLive(closure, site);
}

char *trust_create_buffer(int64_t size, int32_t line, int32_t column) {
  return static_cast<char *>(requireMemory(std::malloc(static_cast<size_t>(size)), {line, column}));
}

void trust_free_buffer(char *buffer) {
  std::free(buffer);
}

}

extern "C" {

[[noreturn]] void trust_panic_with(const char *message, int64_t length) {
  std::string text(message, static_cast<size_t>(length));
  fail(text.c_str(), callerSite);
}

Allocator *trust_enter_permanent() {
  permanentDepth++;
  return std::exchange(current, &general);
}

void trust_leave_permanent(Allocator *previous) {
  permanentDepth--;
  current = previous;
}

}
