#include "lock.hpp"
#include "memory.hpp"

#include "windows.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#if !defined(__wasm__) && !defined(_WIN32)
#include <pthread.h>
#include <signal.h>
#endif
#ifdef __linux__
#include <sys/resource.h>
#include <sys/syscall.h>
#endif
#include <unistd.h>

namespace mero {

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

Allocator general;

}

Context mainContext = {&general, {}, 0, nullptr};
bool isThreaded = false;

#ifdef _WIN32
static const DWORD mainThread = GetCurrentThreadId();
#endif

bool isMainThread() {
#ifdef __wasm__
  return true;
#elif defined(_WIN32)
  return GetCurrentThreadId() == mainThread;
#elif defined(__linux__)
  return syscall(SYS_gettid) == getpid();
#else
  return pthread_main_np() != 0;
#endif
}

Context &threadContext() {
  thread_local Context context = {&general, {}, 0, nullptr};
  thread_local Context *current = nullptr;
  if (current == nullptr) {
    current = &context;
    if (isMainThread()) {
      current = &mainContext;
    }
  }
  return *current;
}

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
  uint64_t id = 0;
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

Site settle(Site site) {
  if (currentContext().caller.line != 0 && (site.line == 0 || isBuiltIn(site.line))) {
    return currentContext().caller;
  }
  return site;
}

bool isLibraryStart(Site site) {
  return currentContext().caller.line == 0 && (site.line == 0 || std::strncmp(sourcePaths[fileOf(site.line)], "<mero:", 6) == 0);
}

void printFunction(const Frame *frame) {
  if (frame != nullptr && frame->name[0] != '\0') {
    std::fprintf(stderr, " in %s", frame->name);
  }
  std::fputc('\n', stderr);
}

void printSite(const char *detail, Site site, const Frame *frame = nullptr) {
  if (site.line == 0) {
    return;
  }
  int32_t file = fileOf(site.line);
  if (detail != nullptr) {
    std::fprintf(stderr, "  %s at ", detail);
  } else {
    std::fprintf(stderr, "  at ");
  }
  std::fprintf(stderr, "%s:%d:%d", sourcePaths[file], site.line - sourceLines[file] + 1, site.column);
  printFunction(frame);
}

Site placeOf(const Frame &frame) {
  return {static_cast<int32_t>(frame.place >> 32), static_cast<int32_t>(frame.place)};
}

void printFrames(const Frame *frame) {
  constexpr size_t shownFirst = 8;
  constexpr size_t shownLast = 3;
  size_t count = 0;
  for (const Frame *entry = frame; entry != nullptr; entry = entry->parent) {
    count++;
  }
  size_t index = 0;
  for (const Frame *entry = frame; entry != nullptr; entry = entry->parent) {
    if (count > shownFirst + shownLast + 1 && index == shownFirst) {
      std::fprintf(stderr, "  ... %zu more calls\n", count - shownFirst - shownLast);
    }
    Site site = placeOf(*entry);
    bool isShown = index < shownFirst || index >= count - shownLast || count <= shownFirst + shownLast + 1;
    if (isShown && site.line != 0 && !isBuiltIn(site.line)) {
      printSite(nullptr, site, entry);
    }
    index++;
  }
}

void printFailure(Site site) {
  const Frame *frame = currentContext().frames;
  printSite(nullptr, settle(site), frame);
  if (frame != nullptr) {
    printFrames(frame->parent);
  }
}

Tracker *tracker = nullptr;
RecursiveLock trackerGuard;
uint64_t blockIds = 0;

class TrackerLock {
public:
  TrackerLock() : isLocked(isThreaded && tracker != nullptr) {
    if (isLocked) {
      trackerGuard.lock();
    }
  }

  ~TrackerLock() {
    if (isLocked) {
      trackerGuard.unlock();
    }
  }

private:
  bool isLocked;
};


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
  TrackerLock lock;
  bool isPermanent = currentContext().permanentDepth > 0 || isLibraryStart(site);
  site = settle(site);
  size_t reserved = size;
  if (reserved == 0) {
    reserved = 1;
  }
  void *memory = requireMemory(std::malloc(reserved), site);
  std::memset(memory, 0xAA, reserved);
  tracker->blocks[reinterpret_cast<uintptr_t>(memory)] = {reserved,       site,  owner, isPart || isPermanent, false, {}, false, isPermanent, ++blockIds};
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
  TrackerLock lock;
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
  TrackerLock lock;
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
  TrackerLock lock;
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
      mero_check_race(&allocator, 1, site.line, site.column);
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

[[gnu::noinline, gnu::cold]] void releaseChecked(void *memory, size_t size, const char *problem, Site site) {
  TrackerLock lock;
  requireOwned(memory, size, site);
  if (findBlock(reinterpret_cast<uintptr_t>(memory))->owner != currentContext().allocator) {
    fail(problem, site);
  }
  trackedRelease(memory, site);
}

void requireLiveAllocator(const Allocator *allocator, Site site) {
  if (tracker != nullptr) {
    checkLive(allocator, site);
  }
}

[[gnu::noinline, gnu::cold]] void *allocateChecked(size_t size, Site site) {
  Allocator &allocator = *currentContext().allocator;
  requireLiveAllocator(&allocator, site);
  return allocate(allocator, size, false, site);
}

inline void *allocateCurrent(size_t size, Site site) {
  if (tracker != nullptr) [[unlikely]] {
    return allocateChecked(size, site);
  }
  Allocator &allocator = *currentContext().allocator;
  if (allocator.isArena) {
    return arenaAllocate(allocator, size, site);
  }
  void *memory = std::malloc(size);
  if (memory == nullptr) [[unlikely]] {
    requireMemory(nullptr, site);
  }
  return memory;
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

void requireArena(const Allocator *allocator, Site site) {
  if (allocator == &general) {
    fail("only an arena can be freed or reset", site);
  }
}

void releaseBox(Box *box, Site site) {
  int64_t left = 0;
  if (isThreaded) {
    left = __atomic_sub_fetch(&box->count, 1, __ATOMIC_ACQ_REL);
  } else {
    left = --box->count;
  }
  if (left == 0) {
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
  TrackerLock lock;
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

#elif defined(_WIN32)

HANDLE faultEvent = nullptr;
const char *volatile faultMessage = nullptr;
const Frame *volatile faultFrame = nullptr;

LONG CALLBACK onFault(EXCEPTION_POINTERS *information) {
  DWORD code = information->ExceptionRecord->ExceptionCode;
  const char *message = nullptr;
  if (code == EXCEPTION_STACK_OVERFLOW) {
    message = "panic: stack overflow\n";
    faultFrame = currentContext().frames;
  } else if (code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_IN_PAGE_ERROR) {
    message = "panic: invalid memory access\n";
  }
  if (message == nullptr) {
    return EXCEPTION_CONTINUE_SEARCH;
  }
  faultMessage = message;
  SetEvent(faultEvent);
  Sleep(INFINITE);
  return EXCEPTION_CONTINUE_SEARCH;
}

DWORD WINAPI reportFault(void *) {
  WaitForSingleObject(faultEvent, INFINITE);
  std::fflush(stdout);
  DWORD written = 0;
  WriteFile(GetStdHandle(STD_ERROR_HANDLE), faultMessage, static_cast<DWORD>(std::strlen(faultMessage)), &written,
            nullptr);
  printFrames(faultFrame);
  TerminateProcess(GetCurrentProcess(), 1);
  return 0;
}

void watchFaults() {
  openConsole();
  faultEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  CloseHandle(CreateThread(nullptr, 65536, reportFault, nullptr, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
  AddVectoredExceptionHandler(1, onFault);
}

#else

thread_local uintptr_t stackLow = 0;
thread_local uintptr_t stackHigh = 0;

void onFault(int, siginfo_t *information, void *) {
  uintptr_t address = reinterpret_cast<uintptr_t>(information->si_addr);
  std::fflush(stdout);
  if (address >= stackLow && address < stackHigh) {
    static const char message[] = "panic: stack overflow\n";
    write(STDERR_FILENO, message, sizeof(message) - 1);
    printFrames(currentContext().frames);
  } else {
    static const char message[] = "panic: invalid memory access\n";
    write(STDERR_FILENO, message, sizeof(message) - 1);
  }
  _exit(1);
}

void watchFaults() {
  struct sigaction action = {};
  action.sa_sigaction = onFault;
  action.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigemptyset(&action.sa_mask);
  sigaction(SIGSEGV, &action, nullptr);
  sigaction(SIGBUS, &action, nullptr);
}

#endif

}

void (*flushFiles)() = nullptr;

void endProcess(int code) {
  if (!isThreaded) {
    std::exit(code);
  }
  if (flushFiles != nullptr) {
    flushFiles();
  }
  std::fflush(stdout);
  _exit(code);
}

#ifdef _WIN32

void watchStack() {
  ULONG size = 65536;
  SetThreadStackGuarantee(&size);
}

void unwatchStack() {}

#elif !defined(__wasm__)

#ifdef __linux__

void measureStack() {
  pthread_attr_t attributes;
  void *start = nullptr;
  size_t size = 0;
  if (pthread_getattr_np(pthread_self(), &attributes) != 0) {
    return;
  }
  pthread_attr_getstack(&attributes, &start, &size);
  pthread_attr_destroy(&attributes);
  stackHigh = reinterpret_cast<uintptr_t>(start) + size;
  if (isMainThread()) {
    rlimit limit = {};
    constexpr size_t largestStack = size_t(1) << 30;
    size = largestStack;
    if (getrlimit(RLIMIT_STACK, &limit) == 0 && limit.rlim_cur < largestStack) {
      size = limit.rlim_cur;
    }
  }
  stackLow = stackHigh - size - (size_t(2) << 20);
}

#else

void measureStack() {
  pthread_t thread = pthread_self();
  stackHigh = reinterpret_cast<uintptr_t>(pthread_get_stackaddr_np(thread));
  stackLow = stackHigh - pthread_get_stacksize_np(thread) - (size_t(2) << 20);
}

#endif

void watchStack() {
  constexpr size_t handlerSize = 64 * 1024;
  thread_local std::unique_ptr<char[]> handlerStack = std::make_unique<char[]>(handlerSize);
  measureStack();
  stack_t stack = {};
  stack.ss_sp = handlerStack.get();
  stack.ss_size = handlerSize;
  sigaltstack(&stack, nullptr);
}

void unwatchStack() {
  stack_t stack = {};
  stack.ss_flags = SS_DISABLE;
  sigaltstack(&stack, nullptr);
}

#endif

bool isDebugging() {
  return tracker != nullptr;
}

uint64_t blockOf(const void *memory) {
  TrackerLock lock;
  const Block *block = findBlock(reinterpret_cast<uintptr_t>(memory));
  if (block == nullptr) {
    return 0;
  }
  return block->id;
}

Site settleSite(Site site) {
  return settle(site);
}

void fail(const char *message, Site site) {
  std::fflush(stdout);
  std::fprintf(stderr, "panic: %s\n", message);
  printFailure(site);
  endProcess(1);
}

void fail(const char *message, Site site, const char *detail, Site origin) {
  std::fflush(stdout);
  std::fprintf(stderr, "panic: %s\n", message);
  printFailure(site);
  printSite(detail, origin);
  endProcess(1);
}

Site librarySite() {
  return currentContext().caller;
}

Text lendText(const char *data, int64_t length) {
  if (tracker == nullptr || length == 0) {
    return {data, length};
  }
  void *copy = trackedAllocate(static_cast<size_t>(length), &general, true, currentContext().caller);
  std::memcpy(copy, data, static_cast<size_t>(length));
  return {static_cast<const char *>(copy), length};
}

void reclaimText(Text text) {
  if (tracker != nullptr && text.length > 0) {
    trackedRelease(const_cast<char *>(text.data), currentContext().caller);
  }
}

char *allocateText(int64_t length, Site site) {
  return static_cast<char *>(allocateCurrent(static_cast<size_t>(length), site));
}

Array *createArray(int64_t length, int64_t elementSize, bool isZeroed, Site site) {
  return createArrayIn(sizeof(Array), length, elementSize, isZeroed, site);
}

Array *createArrayWithText(int64_t length, int64_t elementSize, const char *text, int64_t textLength, Site site) {
  size_t size = static_cast<size_t>(textLength);
  Array *array = createArrayIn(sizeof(Array) + size, length, elementSize, false, site);
  std::memcpy(reinterpret_cast<char *>(array + 1), text, size);
  return array;
}

Array *createArrayIn(size_t headerSize, int64_t length, int64_t elementSize, bool isZeroed, Site site) {
  requireLiveAllocator(currentContext().allocator, site);
  auto *array = static_cast<Array *>(allocate(*currentContext().allocator, headerSize, false, site));
  size_t size = bytesFor(length, elementSize, site);
  *array = {nullptr, length, length, currentContext().allocator};
  if (size == 0) {
    return array;
  }
  if (isZeroed && tracker == nullptr && !currentContext().allocator->isArena) {
    array->data = static_cast<char *>(requireMemory(std::calloc(size, 1), site));
    return array;
  }
  array->data = static_cast<char *>(allocate(*currentContext().allocator, size, true, site));
  if (isZeroed) {
    std::memset(array->data, 0, size);
  }
  return array;
}

}

using namespace mero;

extern "C" {

void mero_start(int32_t flags, const char *const *paths, const int32_t *lines, int32_t count) {
  sourcePaths = paths;
  sourceLines = lines;
  sourceCount = count;
  if ((flags & 1) != 0) {
    tracker = new Tracker();
  }
  if ((flags & 2) != 0) {
    isThreaded = true;
    return;
  }
  watchFaults();
#ifndef __wasm__
  watchStack();
#endif
}

void mero_open_library(int32_t (*initialize)()) {
  static std::atomic<bool> isOpen = false;
  static RecursiveLock guard;
  static bool isOpening = false;
  if (isOpen.load(std::memory_order_acquire)) {
    return;
  }
  std::lock_guard<RecursiveLock> lock(guard);
  if (isOpening) {
    return;
  }
  isOpening = true;
  initialize();
  isOpen.store(true, std::memory_order_release);
}

void mero_finish() {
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

void mero_enter_function(Frame *frame) {
  frame->newest = &currentContext().frames;
  frame->parent = std::exchange(*frame->newest, frame);
}

uint64_t mero_enter_library(int32_t line, int32_t column) {
  uint64_t previous = (static_cast<uint64_t>(static_cast<uint32_t>(currentContext().caller.line)) << 32) |
                      static_cast<uint32_t>(currentContext().caller.column);
  currentContext().caller = {line, column};
  return previous;
}

void mero_leave_library(uint64_t previous) {
  currentContext().caller = {static_cast<int32_t>(previous >> 32), static_cast<int32_t>(previous)};
}

int32_t mero_error_line(int32_t line) {
  if (currentContext().caller.line != 0) {
    return currentContext().caller.line;
  }
  return line;
}

int32_t mero_error_column(int32_t column) {
  if (currentContext().caller.line != 0) {
    return currentContext().caller.column;
  }
  return column;
}

Text mero_error_place(int32_t line, int32_t column) {
  if (line == 0 || isBuiltIn(line)) {
    return {nullptr, 0};
  }
  int32_t file = fileOf(line);
  std::string shown = std::string(sourcePaths[file]) + ":" + std::to_string(line - sourceLines[file] + 1) +
                      ":" + std::to_string(column);
  char *text = allocateText(static_cast<int64_t>(shown.size()), {});
  std::memcpy(text, shown.data(), shown.size());
  return {text, static_cast<int64_t>(shown.size())};
}

void mero_record_test(bool passed) {
  static size_t counts[2] = {};
  if (counts[0] + counts[1] == 0) {
    std::atexit([]() {
      std::printf("  %zu passed, %zu failed\n", counts[1], counts[0]);
      std::fflush(stdout);
      if (counts[0] > 0) {
        std::_Exit(1);
      }
    });
  }
  counts[passed]++;
}

void mero_check_memory(const void *memory, int32_t line, int32_t column) {
  checkLive(memory, {line, column});
}

[[noreturn]] void mero_panic(const char *message, int32_t line, int32_t column) {
  fail(message, {line, column});
}

[[noreturn]] void mero_panic_bounds(int64_t index, int64_t length, int32_t line, int32_t column) {
  char message[128];
  std::snprintf(message, sizeof(message), "index %lld is out of bounds for length %lld",
                static_cast<long long>(index), static_cast<long long>(length));
  fail(message, {line, column});
}

Allocator *mero_create_arena(int32_t line, int32_t column) {
  Site site = {line, column};
  void *memory = allocate(general, sizeof(Allocator), false, site);
  auto *arena = new (memory) Allocator();
  arena->isArena = true;
  if (tracker != nullptr) {
    arena->tracked = new std::vector<void *>();
  }
  return arena;
}

void mero_reset_arena(Allocator *arena, int32_t line, int32_t column) {
  Site site = {line, column};
  requireArena(arena, site);
  requireLiveAllocator(arena, site);
  emptyArena(*arena, true, site);
}

void mero_free_arena(Allocator *arena, int32_t line, int32_t column) {
  Site site = {line, column};
  requireArena(arena, site);
  if (tracker != nullptr) {
    requireOwned(arena, 0, site);
  }
  if (arena == currentContext().allocator) {
    fail("this arena is still the current allocator", site);
  }
  emptyArena(*arena, false, site);
  delete arena->tracked;
  release(general, arena, site);
}

Allocator *mero_get_allocator() {
  return currentContext().allocator;
}

Allocator *mero_set_allocator(Allocator *allocator, int32_t line, int32_t column) {
  requireLiveAllocator(allocator, {line, column});
  return std::exchange(currentContext().allocator, allocator);
}

void mero_free_string(char *data, int64_t length, int32_t line, int32_t column) {
  if (length == 0) {
    return;
  }
  if (tracker != nullptr) [[unlikely]] {
    releaseChecked(data, static_cast<size_t>(length), "this string belongs to another allocator", {line, column});
  } else if (!currentContext().allocator->isArena) {
    std::free(data);
  }
}

void mero_free_array(Array *array, int32_t line, int32_t column) {
  Site site = {line, column};
  if (tracker != nullptr) {
    requireOwned(array, 0, site);
  }
  Allocator &allocator = *array->allocator;
  release(allocator, array->data, site);
  release(allocator, array, site);
}

void mero_free_texts(Array *array, int32_t line, int32_t column) {
  auto *texts = reinterpret_cast<Text *>(array->data);
  for (int64_t index = 0; index < array->length; index++) {
    mero_free_string(const_cast<char *>(texts[index].data), texts[index].length & 0xFFFFFFFF, line, column);
  }
}

void mero_free_lists(Array *array, int32_t line, int32_t column) {
  auto *lists = reinterpret_cast<Array **>(array->data);
  for (int64_t index = 0; index < array->length; index++) {
    mero_free_array(lists[index], line, column);
  }
}

Array *mero_create_array(int64_t length, int64_t elementSize, int32_t line, int32_t column) {
  return createArray(length, elementSize, false, {line, column});
}

Array *mero_new_array(int64_t length, int64_t elementSize, int32_t line, int32_t column) {
  if (length < 0 || length > maximumLength) {
    fail("an array length must be between 0 and 1073741823", {line, column});
  }
  return createArray(length, elementSize, true, {line, column});
}

void mero_grow_array(Array *array, int64_t elementSize, int32_t line, int32_t column) {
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

void *mero_create_object(int64_t size, int32_t line, int32_t column) {
  Site site = {line, column};
  return allocateCurrent(static_cast<size_t>(size), site);
}

void *mero_create_error(int64_t size, int32_t line, int32_t column) {
  return allocate(general, static_cast<size_t>(size), false, {line, column});
}

void mero_free_error(void *error, int32_t line, int32_t column) {
  release(general, error, {line, column});
}

void *mero_create_generator(int64_t size, int32_t line, int32_t column) {
  return mero_create_object(size, line, column);
}

void *mero_create_promise(int64_t size, int32_t line, int32_t column) {
  return allocate(general, static_cast<size_t>(size), false, {line, column});
}

void mero_free_promise(void *promise, int32_t line, int32_t column) {
  release(general, promise, {line, column});
}

void mero_check_promise(const void *promise, int32_t line, int32_t column) {
  TrackerLock lock;
  const Block *block = findBlock(reinterpret_cast<uintptr_t>(promise));
  if (block != nullptr && block->isFreed) {
    fail("this promise was already awaited", {line, column}, "first awaited", block->freedAt);
  }
}

void mero_place_promise(const void *promise, int32_t line, int32_t column) {
  TrackerLock lock;
  Block *block = findBlock(reinterpret_cast<uintptr_t>(promise));
  if (block != nullptr && !block->isFreed) {
    block->site = settle({line, column});
  }
}

void mero_retain_box(Box *box) {
  if (isThreaded) {
    __atomic_add_fetch(&box->count, 1, __ATOMIC_RELAXED);
  } else {
    box->count++;
  }
}

uint64_t mero_hash_text(const char *data, int64_t length) {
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

Text mero_copy_error_text(const char *data, int64_t length, int32_t line, int32_t column) {
  if (length == 0) {
    return {data, 0};
  }
  void *copy = allocate(general, static_cast<size_t>(length), true, {line, column});
  std::memcpy(copy, data, static_cast<size_t>(length));
  return {static_cast<const char *>(copy), length};
}

void mero_free_error_text(char *data, int64_t length, int32_t line, int32_t column) {
  if (length > 0) {
    release(general, data, {line, column});
  }
}

[[noreturn]] void mero_uncaught(const char *name, int64_t nameLength, const char *message, int64_t messageLength,
                                 int32_t line, int32_t column) {
  std::fflush(stdout);
  std::fprintf(stderr, "uncaught %.*s", static_cast<int>(nameLength), name);
  if (messageLength > 0) {
    std::fputs(": ", stderr);
    std::fwrite(message, 1, static_cast<size_t>(messageLength), stderr);
  }
  std::fputc('\n', stderr);
  printSite(nullptr, {line, column});
  endProcess(1);
}

void mero_check_owned(const void *object, int32_t line, int32_t column) {
  requireOwned(object, 0, {line, column});
}

void *mero_create_pointer(int64_t count, int64_t size, int32_t line, int32_t column) {
  Site site = {line, column};
  if (count < 0 || count > maximumLength) {
    fail("a count must be between 0 and 1073741823", site);
  }
  size_t total = static_cast<size_t>(count) * static_cast<size_t>(size);
  void *memory = allocateCurrent(total + (total == 0), site);
  std::memset(memory, 0, total);
  return memory;
}

char *mero_open_text(const char *data, int64_t length, int32_t line, int32_t column) {
  Site site = {line, column};
  size_t size = static_cast<size_t>(length);
  if (std::memchr(data, 0, size) != nullptr) {
    fail("this string holds a zero character, where C would end it", site);
  }
  auto *text = static_cast<char *>(std::malloc(size + 1));
  if (text == nullptr) {
    fail("out of memory", site);
  }
  std::memcpy(text, data, size);
  text[size] = 0;
  return text;
}

char *mero_create_text(const char *data, int64_t length, int32_t line, int32_t column) {
  Site site = {line, column};
  size_t size = static_cast<size_t>(length);
  if (std::memchr(data, 0, size) != nullptr) {
    fail("this string holds a zero character, where C would end it", site);
  }
  auto *text = static_cast<char *>(allocateCurrent(size + 1, site));
  std::memcpy(text, data, size);
  text[size] = 0;
  return text;
}

void mero_close_text(char *text) {
  std::free(text);
}

Text mero_text_at(const char *data, int64_t length, int32_t line, int32_t column) {
  if (length < 0) {
    length = static_cast<int64_t>(std::strlen(data));
  }
  if (length == 0) {
    return {"", 0};
  }
  auto *text = static_cast<char *>(allocateCurrent(static_cast<size_t>(length), {line, column}));
  std::memcpy(text, data, static_cast<size_t>(length));
  return {text, length};
}

void mero_free_object(void *object, int32_t line, int32_t column) {
  if (tracker != nullptr) [[unlikely]] {
    releaseChecked(object, 0, "this object belongs to another allocator", {line, column});
  } else if (!currentContext().allocator->isArena) {
    std::free(object);
  }
}

Box *mero_create_box(int64_t size, int32_t line, int32_t column) {
  auto *box = static_cast<Box *>(allocate(general, static_cast<size_t>(size), true, {line, column}));
  box->count = 1;
  return box;
}

void mero_release_box(Box *box, int32_t line, int32_t column) {
  releaseBox(box, {line, column});
}

Closure *mero_create_closure(int64_t size, int64_t boxCount, int32_t line, int32_t column) {
  Site site = {line, column};
  requireLiveAllocator(currentContext().allocator, site);
  auto *closure = static_cast<Closure *>(allocate(*currentContext().allocator, static_cast<size_t>(size), false, site));
  *closure = {currentContext().allocator, nullptr, nullptr, boxCount};
  if (currentContext().allocator->isArena && boxCount > 0) {
    closure->next = currentContext().allocator->closures;
    if (closure->next != nullptr) {
      closure->next->previous = closure;
    }
    currentContext().allocator->closures = closure;
  }
  return closure;
}

void mero_free_closure(Closure *closure, int32_t line, int32_t column) {
  if (closure == nullptr) {
    return;
  }
  Site site = {line, column};
  if (tracker != nullptr) {
    TrackerLock lock;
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

void *mero_create_callback(int64_t size, int32_t line, int32_t column) {
  TrackerLock lock;
  void *memory = allocate(general, static_cast<size_t>(size), true, {line, column});
  tracker->blocks.at(reinterpret_cast<uintptr_t>(memory)).isCallback = true;
  return memory;
}

void mero_end_callback(void *memory, int32_t line, int32_t column) {
  release(general, memory, {line, column});
}

void mero_check_closure(const void *closure, int32_t line, int32_t column) {
  TrackerLock lock;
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

char *mero_create_buffer(int64_t size, int32_t line, int32_t column) {
  return static_cast<char *>(requireMemory(std::malloc(static_cast<size_t>(size)), {line, column}));
}

void mero_free_buffer(char *buffer) {
  std::free(buffer);
}

}

extern "C" {

[[noreturn]] void mero_panic_with(const char *message, int64_t length) {
  std::string text(message, static_cast<size_t>(length));
  fail(text.c_str(), currentContext().caller);
}

Allocator *mero_enter_permanent() {
  currentContext().permanentDepth++;
  return std::exchange(currentContext().allocator, &general);
}

void mero_leave_permanent(Allocator *previous) {
  currentContext().permanentDepth--;
  currentContext().allocator = previous;
}

}
