#include "lock.hpp"
#include "threads.hpp"

#include "system.hpp"
#include "tasks.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <condition_variable>
#include <unordered_map>
#include <utility>

#ifndef __wasm__
#include <pthread.h>
#endif
#ifdef __APPLE__
#include <sys/sysctl.h>
#elif defined(__linux__)
#include <sched.h>
#elif defined(_WIN32)
#include "windows.hpp"
#endif

namespace trust {

namespace {

struct Access {
  uint32_t slot = 0;
  uint32_t time = 0;
  Site site;
};

struct Cell {
  uint64_t block = 0;
  Access write;
  std::vector<Access> reads;
};

struct Races {
  Lock guard;
  std::unordered_map<uintptr_t, Cell> cells;
  std::unordered_map<uintptr_t, Clock> signals;
  std::vector<uint32_t> freeSlots;
  std::vector<uint32_t> lastTimes = {1};
};

constexpr size_t cellLimit = size_t(4) << 20;

Races *races = nullptr;
thread_local Clock threadClock = {1};
thread_local uint32_t threadSlot = 0;

void joinClocks(Clock &target, const Clock &source) {
  if (target.size() < source.size()) {
    target.resize(source.size());
  }
  for (size_t index = 0; index < source.size(); index++) {
    target[index] = std::max(target[index], source[index]);
  }
}

bool happenedBefore(const Access &access) {
  return access.slot < threadClock.size() && access.time <= threadClock[access.slot];
}

[[noreturn]] void failRace(const Access &other, bool otherWrites, Site site) {
  const char *detail = "read by another thread";
  if (otherWrites) {
    detail = "changed by another thread";
  }
  fail("data race: two threads use this value at the same time without a lock", site, detail, other.site);
}

}

void releaseClock(Clock &clock) {
  if (races == nullptr) {
    return;
  }
  joinClocks(clock, threadClock);
  threadClock[threadSlot]++;
}

void acquireClock(const Clock &clock) {
  if (races != nullptr) {
    joinClocks(threadClock, clock);
  }
}

}

using namespace trust;

extern "C" void trust_check_race(const void *memory, int32_t isWrite, int32_t line, int32_t column) {
  if (races == nullptr) {
    return;
  }
  uint64_t block = blockOf(memory);
  Site site = settleSite({line, column});
  std::unique_lock<Lock> lock(races->guard);
  if (races->cells.size() > cellLimit) {
    races->cells.clear();
  }
  Cell &cell = races->cells[reinterpret_cast<uintptr_t>(memory)];
  if (cell.block != block) {
    cell = Cell();
    cell.block = block;
  }
  Access current = {threadSlot, threadClock[threadSlot], site};
  if (cell.write.time != 0 && !happenedBefore(cell.write)) {
    Access other = cell.write;
    lock.unlock();
    failRace(other, true, site);
  }
  if (isWrite == 0) {
    for (Access &read : cell.reads) {
      if (read.slot == threadSlot || happenedBefore(read)) {
        read = current;
        return;
      }
    }
    cell.reads.push_back(current);
    return;
  }
  for (const Access &read : cell.reads) {
    if (!happenedBefore(read)) {
      Access other = read;
      lock.unlock();
      failRace(other, false, site);
    }
  }
  cell.reads.clear();
  cell.write = current;
}

#ifdef __wasm__

namespace trust {

void waitForThreads() {}

}

extern "C" {

#ifdef __wasi__

int __cxa_atexit(void (*callback)(void *), void *value, void *library);

int __cxa_thread_atexit(void (*callback)(void *), void *value, void *library) {
  return __cxa_atexit(callback, value, library);
}

#endif

uint64_t trust_start_thread(void (*)(void *), void *) {
  fail("threads do not work in WebAssembly", librarySite());
}

void trust_join_thread(uint64_t) {}

int32_t trust_watch_thread(uint64_t) {
  return 1;
}

uint64_t trust_create_mutex() {
  return 1;
}

void trust_lock_mutex(uint64_t) {}

int32_t trust_try_mutex(uint64_t) {
  return 1;
}

void trust_unlock_mutex(uint64_t) {}

void trust_free_mutex(uint64_t) {}

uint64_t trust_create_condition() {
  return 1;
}

void trust_await_condition(uint64_t, uint64_t) {
  fail("this wait would never end, because there are no other threads", librarySite());
}

void trust_signal_condition(uint64_t) {}

void trust_signal_all(uint64_t) {}

void trust_free_condition(uint64_t) {}

double trust_count_cores() {
  return 1;
}

}

#else

namespace {

struct Thread {
  pthread_t handle = {};
  void (*code)(void *) = nullptr;
  void *environment = nullptr;
  Site caller;
  uint32_t slot = 0;
  Clock clock;
  Lock guard;
  Loop *loop = nullptr;
  Task *watcher = nullptr;
  bool isDone = false;
};

struct Mutex {
  pthread_mutex_t handle;
  std::atomic<pthread_t> owner = pthread_t();
  Clock clock;
};

Lock countGuard;
std::condition_variable countChanged;
size_t runningThreads = 0;

Thread &threadOf(uint64_t handle) {
  return *reinterpret_cast<Thread *>(static_cast<uintptr_t>(handle));
}

Mutex &mutexOf(uint64_t handle) {
  return *reinterpret_cast<Mutex *>(static_cast<uintptr_t>(handle));
}

pthread_cond_t &conditionOf(uint64_t handle) {
  return *reinterpret_cast<pthread_cond_t *>(static_cast<uintptr_t>(handle));
}

void *runThread(void *argument) {
  auto &thread = *static_cast<Thread *>(argument);
  watchStack();
  currentContext().caller = thread.caller;
  if (races != nullptr) {
    threadSlot = thread.slot;
    threadClock = thread.clock;
  }
  thread.code(thread.environment);
  {
    std::lock_guard<Lock> lock(thread.guard);
    if (races != nullptr) {
      thread.clock = threadClock;
      std::lock_guard<Lock> hold(races->guard);
      races->lastTimes[threadSlot] = threadClock[threadSlot];
    }
    thread.isDone = true;
    if (thread.watcher != nullptr) {
      finishJob(thread.loop, thread.watcher, SignalReady);
    }
  }
  unwatchStack();
  std::lock_guard<Lock> lock(countGuard);
  runningThreads--;
  countChanged.notify_all();
  return nullptr;
}

}

namespace trust {

void waitForThreads() {
  std::unique_lock<Lock> lock(countGuard);
  countChanged.wait(lock, [] { return runningThreads == 0; });
}

}

extern "C" {

uint64_t trust_start_thread(void (*code)(void *), void *environment) {
  if (!isThreaded) {
    isThreaded = true;
  }
  if (isDebugging() && races == nullptr) {
    races = new Races();
  }
  auto *thread = new Thread();
  thread->code = code;
  thread->environment = environment;
  thread->caller = currentContext().caller;
  if (races != nullptr) {
    std::lock_guard<Lock> lock(races->guard);
    if (races->freeSlots.empty()) {
      thread->slot = static_cast<uint32_t>(races->lastTimes.size());
      races->lastTimes.push_back(0);
    } else {
      thread->slot = races->freeSlots.back();
      races->freeSlots.pop_back();
    }
    thread->clock = threadClock;
    if (thread->clock.size() <= thread->slot) {
      thread->clock.resize(thread->slot + 1);
    }
    thread->clock[thread->slot] = races->lastTimes[thread->slot] + 1;
    threadClock[threadSlot]++;
  }
  {
    std::lock_guard<Lock> lock(countGuard);
    runningThreads++;
  }
  pthread_attr_t attributes;
  pthread_attr_init(&attributes);
  pthread_attr_setstacksize(&attributes, size_t(8) << 20);
  int problem = pthread_create(&thread->handle, &attributes, runThread, thread);
  pthread_attr_destroy(&attributes);
  if (problem != 0) {
    fail("the system cannot start another thread", librarySite());
  }
  return reinterpret_cast<uintptr_t>(thread);
}

void trust_join_thread(uint64_t handle) {
  Thread &thread = threadOf(handle);
  if (pthread_equal(thread.handle, pthread_self())) {
    fail("a thread cannot join itself", librarySite());
  }
  pthread_join(thread.handle, nullptr);
  if (races != nullptr) {
    acquireClock(thread.clock);
    std::lock_guard<Lock> lock(races->guard);
    races->freeSlots.push_back(thread.slot);
  }
  delete &thread;
}

int32_t trust_watch_thread(uint64_t handle) {
  Thread &thread = threadOf(handle);
  std::lock_guard<Lock> lock(thread.guard);
  if (thread.isDone) {
    return 1;
  }
  beginJob();
  thread.loop = currentLoop();
  thread.watcher = currentTask();
  return 0;
}

uint64_t trust_create_mutex() {
  auto *mutex = new Mutex();
  pthread_mutex_init(&mutex->handle, nullptr);
  return reinterpret_cast<uintptr_t>(mutex);
}

void trust_lock_mutex(uint64_t handle) {
  Mutex &mutex = mutexOf(handle);
  if (mutex.owner.load(std::memory_order_relaxed) == pthread_self()) {
    fail("this thread already holds this lock, so it would wait for itself", librarySite());
  }
  pthread_mutex_lock(&mutex.handle);
  mutex.owner.store(pthread_self(), std::memory_order_relaxed);
  acquireClock(mutex.clock);
}

int32_t trust_try_mutex(uint64_t handle) {
  Mutex &mutex = mutexOf(handle);
  if (mutex.owner.load(std::memory_order_relaxed) == pthread_self() || pthread_mutex_trylock(&mutex.handle) != 0) {
    return 0;
  }
  mutex.owner.store(pthread_self(), std::memory_order_relaxed);
  acquireClock(mutex.clock);
  return 1;
}

void trust_unlock_mutex(uint64_t handle) {
  Mutex &mutex = mutexOf(handle);
  if (mutex.owner.load(std::memory_order_relaxed) != pthread_self()) {
    fail("this thread does not hold this lock, so it cannot unlock it", librarySite());
  }
  releaseClock(mutex.clock);
  mutex.owner.store(pthread_t(), std::memory_order_relaxed);
  pthread_mutex_unlock(&mutex.handle);
}

void trust_free_mutex(uint64_t handle) {
  Mutex &mutex = mutexOf(handle);
  if (mutex.owner.load(std::memory_order_relaxed) != pthread_t()) {
    fail("this lock is still held, so it cannot be freed", librarySite());
  }
  pthread_mutex_destroy(&mutex.handle);
  delete &mutex;
}

uint64_t trust_create_condition() {
  auto *condition = new pthread_cond_t();
  pthread_cond_init(condition, nullptr);
  return reinterpret_cast<uintptr_t>(condition);
}

void trust_await_condition(uint64_t condition, uint64_t handle) {
  Mutex &mutex = mutexOf(handle);
  releaseClock(mutex.clock);
  mutex.owner.store(pthread_t(), std::memory_order_relaxed);
  pthread_cond_wait(&conditionOf(condition), &mutex.handle);
  mutex.owner.store(pthread_self(), std::memory_order_relaxed);
  acquireClock(mutex.clock);
}

void trust_signal_condition(uint64_t condition) {
  pthread_cond_signal(&conditionOf(condition));
}

void trust_signal_all(uint64_t condition) {
  pthread_cond_broadcast(&conditionOf(condition));
}

void trust_free_condition(uint64_t handle) {
  pthread_cond_t &condition = conditionOf(handle);
  pthread_cond_destroy(&condition);
  delete &condition;
}

#ifdef _WIN32

double trust_count_cores() {
  return std::max<double>(GetActiveProcessorCount(ALL_PROCESSOR_GROUPS), 1);
}

#elif defined(__linux__)

double trust_count_cores() {
  cpu_set_t allowed;
  CPU_ZERO(&allowed);
  if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0) {
    return 1;
  }
  return std::max(CPU_COUNT(&allowed), 1);
}

#else

double trust_count_cores() {
  int count = 0;
  size_t size = sizeof(count);
  if (sysctlbyname("hw.activecpu", &count, &size, nullptr, 0) != 0 || count < 1) {
    return 1;
  }
  return count;
}

#endif

}

#endif

namespace {

std::unique_lock<Lock> syncAddress(const void *address) {
  if (races == nullptr) {
    return {};
  }
  std::unique_lock<Lock> lock(races->guard);
  Clock &clock = races->signals[reinterpret_cast<uintptr_t>(address)];
  joinClocks(threadClock, clock);
  joinClocks(clock, threadClock);
  threadClock[threadSlot]++;
  return lock;
}

int64_t *cellOf(uint64_t address) {
  return reinterpret_cast<int64_t *>(static_cast<uintptr_t>(address));
}

}

extern "C" {

int64_t trust_atomic_load(uint64_t address) {
  std::unique_lock<Lock> turn = syncAddress(cellOf(address));
  return __atomic_load_n(cellOf(address), __ATOMIC_SEQ_CST);
}

void trust_atomic_store(uint64_t address, int64_t value) {
  std::unique_lock<Lock> turn = syncAddress(cellOf(address));
  __atomic_store_n(cellOf(address), value, __ATOMIC_SEQ_CST);
}

int64_t trust_atomic_add(uint64_t address, int64_t value) {
  std::unique_lock<Lock> turn = syncAddress(cellOf(address));
  return __atomic_fetch_add(cellOf(address), value, __ATOMIC_SEQ_CST);
}

int64_t trust_atomic_exchange(uint64_t address, int64_t value) {
  std::unique_lock<Lock> turn = syncAddress(cellOf(address));
  return __atomic_exchange_n(cellOf(address), value, __ATOMIC_SEQ_CST);
}

int32_t trust_atomic_replace(uint64_t address, int64_t expected, int64_t value) {
  std::unique_lock<Lock> turn = syncAddress(cellOf(address));
  bool isReplaced =
      __atomic_compare_exchange_n(cellOf(address), &expected, value, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
  if (isReplaced) {
    return 1;
  }
  return 0;
}

}
