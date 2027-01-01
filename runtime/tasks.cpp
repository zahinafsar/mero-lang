#include "lock.hpp"
#include "tasks.hpp"

#include "system.hpp"
#include "threads.hpp"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <utility>
#include <vector>

#include <time.h>
#include <unistd.h>

#ifdef _WIN32
#include "windows.hpp"
#elif defined(__linux__)
#include <sys/epoll.h>
#include <sys/eventfd.h>
#elif !defined(__wasm__)
#include <sys/event.h>
#include <sys/types.h>
#endif

namespace trust {

enum TaskFlag : uint32_t {
  TaskDone = 1,
  TaskDetached = 2,
  TaskListed = 4,
  TaskClaimed = 8,
  TaskQueued = 16,
};

struct Timer {
  double deadline;
  uint64_t order;
  double id;
  Task *task;
  Watch *watch;
};

struct Arrival {
  Task *task;
  int32_t signal;
};

void closeDescriptor(int descriptor) {
#ifdef _WIN32
  closesocket(static_cast<SOCKET>(descriptor));
#else
  close(descriptor);
#endif
}

struct Loop {
  Task *current = nullptr;
  Task *first = nullptr;
  Task *last = nullptr;
  Task *failed = nullptr;
  Task anchor = {};
  std::vector<Timer> timers;
  uint64_t timerOrder = 0;
  size_t sleepers = 0;
  size_t waits = 0;
  size_t jobs = 0;
  int queue = -1;
  int bell = -1;
  std::vector<Watch *> watches;
  bool isWakeable = false;
  uint32_t turns = 0;
  Lock guard;
  std::vector<Arrival> arrivals;
  std::vector<Watch *> closed;
  Clock clock;
  std::vector<double> intervals;
  double timerIds = 0;

  ~Loop() {
    if (queue != -1) {
      close(queue);
    }
    if (bell != -1) {
      closeDescriptor(bell);
    }
  }
};

namespace {

thread_local Loop loop;

void (*resumeFrame)(void *) = nullptr;
void (*reportError)(void *) = nullptr;

bool isLater(const Timer &left, const Timer &right) {
  if (left.deadline != right.deadline) {
    return left.deadline > right.deadline;
  }
  return left.order > right.order;
}

void addTimer(Timer timer) {
  timer.order = loop.timerOrder++;
  loop.timers.push_back(timer);
  std::push_heap(loop.timers.begin(), loop.timers.end(), isLater);
}

void enqueue(Task *task) {
  if ((task->flags & TaskQueued) != 0) {
    return;
  }
  task->flags |= TaskQueued;
  task->next = nullptr;
  if (loop.last == nullptr) {
    loop.first = task;
  } else {
    loop.last->next = task;
  }
  loop.last = task;
}

Task *dequeue() {
  Task *task = loop.first;
  if (task != nullptr) {
    task->flags &= ~static_cast<uint32_t>(TaskQueued);
    loop.first = task->next;
    if (loop.first == nullptr) {
      loop.last = nullptr;
    }
  }
  return task;
}

void listFailure(Task *task) {
  task->flags |= TaskListed;
  task->previous = nullptr;
  task->next = loop.failed;
  if (task->next != nullptr) {
    task->next->previous = task;
  }
  loop.failed = task;
}

void unlistFailure(Task *task) {
  if ((task->flags & TaskListed) == 0) {
    return;
  }
  task->flags &= ~static_cast<uint32_t>(TaskListed);
  if (task->previous != nullptr) {
    task->previous->next = task->next;
  } else {
    loop.failed = task->next;
  }
  if (task->next != nullptr) {
    task->next->previous = task->previous;
  }
}

void pauseTask(Task *task) {
  std::swap(currentContext(), task->saved);
  loop.current = task->resumer;
}

void resumeTask(Task *task) {
  std::swap(currentContext(), task->saved);
  task->resumer = std::exchange(loop.current, task);
  resumeFrame(task->frame);
}

void fireWatch(Watch *watch, bool writes, int32_t signal) {
  Task **waiting = &watch->reader;
  double *deadline = &watch->readDeadline;
  if (writes) {
    waiting = &watch->writer;
    deadline = &watch->writeDeadline;
  }
  Task *task = std::exchange(*waiting, nullptr);
  *deadline = 0;
  if (task != nullptr) {
    loop.waits--;
    wakeTask(task, signal);
  }
}

double nextDeadline(const Watch &watch) {
  if (watch.readDeadline == 0) {
    return watch.writeDeadline;
  }
  if (watch.writeDeadline == 0) {
    return watch.readDeadline;
  }
  return std::min(watch.readDeadline, watch.writeDeadline);
}

void queueWatch(Watch *watch) {
  double deadline = nextDeadline(*watch);
  if (deadline != 0 && !watch->isQueued) {
    watch->isQueued = true;
    addTimer({deadline, 0, 0, nullptr, watch});
  }
}

bool fireTimer(double now) {
  if (loop.timers.empty() || loop.timers.front().deadline > now) {
    return false;
  }
  std::pop_heap(loop.timers.begin(), loop.timers.end(), isLater);
  Timer timer = loop.timers.back();
  loop.timers.pop_back();
  if (timer.watch == nullptr) {
    loop.sleepers--;
    wakeTask(timer.task, SignalReady);
    return true;
  }
  Watch *watch = timer.watch;
  watch->isQueued = false;
  if (watch->descriptor == -1) {
    delete watch;
    return true;
  }
  if (watch->readDeadline != 0 && watch->readDeadline <= now) {
    fireWatch(watch, false, SignalTimeout);
  }
  if (watch->writeDeadline != 0 && watch->writeDeadline <= now) {
    fireWatch(watch, true, SignalTimeout);
  }
  queueWatch(watch);
  return true;
}

#ifdef __wasm__

void pollEvents(double milliseconds) {
  if (milliseconds > 0) {
    timespec rest = {static_cast<time_t>(milliseconds / 1000), static_cast<long>(std::fmod(milliseconds, 1000) * 1e6)};
    nanosleep(&rest, nullptr);
  }
}

#else

void takeArrivals() {
  std::vector<Arrival> arrivals;
  {
    std::lock_guard<Lock> lock(loop.guard);
    arrivals.swap(loop.arrivals);
    acquireClock(loop.clock);
  }
  for (const Arrival &arrival : arrivals) {
    loop.jobs--;
    wakeTask(arrival.task, arrival.signal);
  }
}

#ifdef _WIN32

void pollEvents(double milliseconds) {
  std::vector<WSAPOLLFD> waiting;
  std::vector<Watch *> owners;
  if (loop.bell != -1) {
    waiting.push_back({static_cast<SOCKET>(loop.bell), POLLRDNORM, 0});
    owners.push_back(nullptr);
  }
  for (Watch *watch : loop.watches) {
    SHORT wanted = 0;
    if (watch->reader != nullptr) {
      wanted |= POLLRDNORM;
    }
    if (watch->writer != nullptr) {
      wanted |= POLLWRNORM;
    }
    if (wanted != 0) {
      waiting.push_back({static_cast<SOCKET>(watch->descriptor), wanted, 0});
      owners.push_back(watch);
    }
  }
  int rest = -1;
  if (milliseconds >= 0) {
    rest = static_cast<int>(std::ceil(std::min(milliseconds, 86400000.0)));
  }
  if (waiting.empty()) {
    Sleep(static_cast<DWORD>(std::max(rest, 0)));
    return;
  }
  if (WSAPoll(waiting.data(), static_cast<ULONG>(waiting.size()), rest) <= 0) {
    return;
  }
  for (size_t index = 0; index < waiting.size(); index++) {
    SHORT found = waiting[index].revents;
    Watch *watch = owners[index];
    if (found == 0) {
      continue;
    }
    if (watch == nullptr) {
      char rings[64];
      while (recv(static_cast<SOCKET>(loop.bell), rings, sizeof(rings), 0) > 0) {
      }
      takeArrivals();
      continue;
    }
    bool isBroken = (found & (POLLERR | POLLHUP | POLLNVAL)) != 0;
    if (watch->descriptor != -1 && watch->reader != nullptr && (isBroken || (found & POLLRDNORM) != 0)) {
      fireWatch(watch, false, SignalReady);
    }
    if (watch->descriptor != -1 && watch->writer != nullptr && (isBroken || (found & POLLWRNORM) != 0)) {
      fireWatch(watch, true, SignalReady);
    }
  }
}

#elif defined(__linux__)

int eventQueue() {
  if (loop.queue == -1) {
    loop.queue = epoll_create1(EPOLL_CLOEXEC);
    if (loop.queue == -1) {
      fail("the system has no event queue left", librarySite());
    }
  }
  return loop.queue;
}

void pollEvents(double milliseconds) {
  epoll_event events[256];
  int rest = -1;
  if (milliseconds >= 0) {
    rest = static_cast<int>(std::ceil(std::min(milliseconds, 86400000.0)));
  }
  int count = epoll_wait(eventQueue(), events, 256, rest);
  for (int index = 0; index < count; index++) {
    const epoll_event &event = events[index];
    auto *watch = static_cast<Watch *>(event.data.ptr);
    if (watch == nullptr) {
      uint64_t rings = 0;
      while (read(loop.bell, &rings, sizeof(rings)) == -1 && errno == EINTR) {
      }
      takeArrivals();
      continue;
    }
    bool isBroken = (event.events & (EPOLLERR | EPOLLHUP)) != 0;
    if (watch->descriptor != -1 && (isBroken || (event.events & (EPOLLIN | EPOLLRDHUP)) != 0)) {
      fireWatch(watch, false, SignalReady);
    }
    if (watch->descriptor != -1 && (isBroken || (event.events & EPOLLOUT) != 0)) {
      fireWatch(watch, true, SignalReady);
    }
  }
}

#else

int eventQueue() {
  if (loop.queue == -1) {
    loop.queue = kqueue();
    if (loop.queue == -1) {
      fail("the system has no event queue left", librarySite());
    }
  }
  return loop.queue;
}

void pollEvents(double milliseconds) {
  struct kevent events[256];
  timespec rest = {};
  timespec *limit = nullptr;
  if (milliseconds >= 0) {
    milliseconds = std::min(milliseconds, 86400000.0);
    rest.tv_sec = static_cast<time_t>(milliseconds / 1000);
    rest.tv_nsec = static_cast<long>(std::fmod(milliseconds, 1000) * 1e6);
    limit = &rest;
  }
  int count = kevent(eventQueue(), nullptr, 0, events, 256, limit);
  for (int index = 0; index < count; index++) {
    const struct kevent &event = events[index];
    if (event.filter == EVFILT_USER) {
      takeArrivals();
      continue;
    }
    auto *watch = static_cast<Watch *>(event.udata);
    if (watch->descriptor != -1) {
      fireWatch(watch, event.filter == EVFILT_WRITE, SignalReady);
    }
  }
}

#endif

#endif

void releaseClosed() {
  for (Watch *watch : loop.closed) {
    if (!watch->isQueued) {
      delete watch;
    }
  }
  loop.closed.clear();
}

bool runUntil(const Task *target) {
  while (true) {
    for (Task *task = dequeue(); task != nullptr; task = dequeue()) {
      if (task == target) {
        return true;
      }
      resumeTask(task);
      if ((++loop.turns & 255) == 0 && (loop.queue != -1 || !loop.watches.empty())) {
        pollEvents(0);
      }
    }
    releaseClosed();
    double now = 0;
    if (!loop.timers.empty()) {
      now = steadyTime();
      if (fireTimer(now)) {
        continue;
      }
    }
    if (loop.sleepers == 0 && loop.waits == 0 && loop.jobs == 0) {
      return false;
    }
    double rest = -1;
    if (!loop.timers.empty()) {
      rest = loop.timers.front().deadline - now;
    }
    pollEvents(rest);
  }
}

}

Task *currentTask() {
  return loop.current;
}

Loop *currentLoop() {
  return &loop;
}

void wakeTask(Task *task, int32_t signal) {
  task->signal = signal;
  enqueue(task);
}

double steadyTime() {
  timespec now = {};
  clock_gettime(CLOCK_MONOTONIC, &now);
  return static_cast<double>(now.tv_sec) * 1000 + static_cast<double>(now.tv_nsec) / 1e6;
}

#ifdef _WIN32

void hearWatch(Watch *watch, bool) {
  if (!watch->hearsReads) {
    watch->hearsReads = true;
    loop.watches.push_back(watch);
  }
}

void beginJob() {
  if (!loop.isWakeable) {
    loop.isWakeable = true;
    startSockets();
    SOCKET bell = socket(AF_INET, SOCK_DGRAM, 0);
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(address);
    u_long on = 1;
    bool isReady = bell != INVALID_SOCKET && bind(bell, reinterpret_cast<sockaddr *>(&address), size) == 0 &&
                   getsockname(bell, reinterpret_cast<sockaddr *>(&address), &size) == 0 &&
                   connect(bell, reinterpret_cast<sockaddr *>(&address), size) == 0 &&
                   ioctlsocket(bell, FIONBIO, &on) == 0;
    if (!isReady) {
      fail("the system has no event queue left", librarySite());
    }
    loop.bell = static_cast<int>(bell);
  }
  loop.jobs++;
}

void finishJob(Loop *target, Task *task, int32_t signal) {
  std::lock_guard<Lock> lock(target->guard);
  target->arrivals.push_back({task, signal});
  releaseClock(target->clock);
  send(static_cast<SOCKET>(target->bell), "!", 1, 0);
}

#elif defined(__linux__)

void hearWatch(Watch *watch, bool writes) {
  bool *isHeard = &watch->hearsReads;
  if (writes) {
    isHeard = &watch->hearsWrites;
  }
  if (*isHeard) {
    return;
  }
  int operation = EPOLL_CTL_ADD;
  if (watch->hearsReads || watch->hearsWrites) {
    operation = EPOLL_CTL_MOD;
  }
  *isHeard = true;
  epoll_event event = {};
  event.events = EPOLLET;
  if (watch->hearsReads) {
    event.events |= EPOLLIN | EPOLLRDHUP;
  }
  if (watch->hearsWrites) {
    event.events |= EPOLLOUT;
  }
  event.data.ptr = watch;
  if (epoll_ctl(eventQueue(), operation, watch->descriptor, &event) != 0) {
    fail("the system cannot watch another connection", librarySite());
  }
}

void beginJob() {
  if (!loop.isWakeable) {
    loop.isWakeable = true;
    loop.bell = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    epoll_event event = {};
    event.events = EPOLLIN | EPOLLET;
    if (loop.bell == -1 || epoll_ctl(eventQueue(), EPOLL_CTL_ADD, loop.bell, &event) != 0) {
      fail("the system has no event queue left", librarySite());
    }
  }
  loop.jobs++;
}

void finishJob(Loop *target, Task *task, int32_t signal) {
  std::lock_guard<Lock> lock(target->guard);
  target->arrivals.push_back({task, signal});
  releaseClock(target->clock);
  uint64_t ring = 1;
  while (write(target->bell, &ring, sizeof(ring)) == -1 && errno == EINTR) {
  }
}

#elif !defined(__wasm__)

void hearWatch(Watch *watch, bool writes) {
  bool *isHeard = &watch->hearsReads;
  int16_t filter = EVFILT_READ;
  if (writes) {
    isHeard = &watch->hearsWrites;
    filter = EVFILT_WRITE;
  }
  if (*isHeard) {
    return;
  }
  *isHeard = true;
  struct kevent change;
  EV_SET(&change, static_cast<uintptr_t>(watch->descriptor), filter, EV_ADD | EV_CLEAR, 0, 0, watch);
  if (kevent(eventQueue(), &change, 1, nullptr, 0, nullptr) != 0) {
    fail("the system cannot watch another connection", librarySite());
  }
}

void beginJob() {
  if (!loop.isWakeable) {
    loop.isWakeable = true;
    struct kevent change;
    EV_SET(&change, 1, EVFILT_USER, EV_ADD | EV_CLEAR, 0, 0, nullptr);
    kevent(eventQueue(), &change, 1, nullptr, 0, nullptr);
  }
  loop.jobs++;
}

void finishJob(Loop *target, Task *task, int32_t signal) {
  std::lock_guard<Lock> lock(target->guard);
  target->arrivals.push_back({task, signal});
  releaseClock(target->clock);
  struct kevent change;
  EV_SET(&change, 1, EVFILT_USER, 0, NOTE_TRIGGER, 0, nullptr);
  kevent(target->queue, &change, 1, nullptr, 0, nullptr);
}

#endif

void requireOwnLoop(const Watch *watch) {
  if (watch->loop != nullptr && watch->loop != &loop) {
    fail("this connection belongs to another thread", librarySite());
  }
}

void interruptWatch(Watch *watch, int32_t signal) {
  requireOwnLoop(watch);
  fireWatch(watch, false, signal);
  fireWatch(watch, true, signal);
}

void closeWatch(Watch *watch) {
  interruptWatch(watch, SignalClosed);
  if (watch->descriptor != -1) {
    if (watch->hearsReads) {
      std::erase(loop.watches, watch);
    }
    closeDescriptor(watch->descriptor);
    watch->descriptor = -1;
  }
  loop.closed.push_back(watch);
}

void awaitWatch(Watch *watch, bool writes, double milliseconds) {
  requireOwnLoop(watch);
  watch->loop = &loop;
#ifndef __wasm__
  hearWatch(watch, writes);
#endif
  double deadline = 0;
  if (milliseconds > 0) {
    deadline = steadyTime() + milliseconds;
  }
  Task **waiting = &watch->reader;
  if (writes) {
    waiting = &watch->writer;
    watch->writeDeadline = deadline;
  } else {
    watch->readDeadline = deadline;
  }
  if (*waiting != nullptr) {
    fail("two tasks cannot wait for the same connection at the same time", librarySite());
  }
  *waiting = loop.current;
  loop.waits++;
  queueWatch(watch);
}

}

using namespace trust;

namespace {

Task *taskAt(uint64_t handle) {
  return reinterpret_cast<Task *>(static_cast<uintptr_t>(handle));
}

void settle(Task *task, void *error) {
  task->flags |= TaskDone;
  task->error = error;
  if (Task *waiter = std::exchange(task->waiter, nullptr)) {
    enqueue(waiter);
  } else if (error != nullptr) {
    if ((task->flags & TaskDetached) != 0) {
      reportError(error);
    }
    listFailure(task);
  }
}

}

extern "C" {

void trust_start_tasks(void (*resume)(void *), void (*report)(void *)) {
  resumeFrame = resume;
  reportError = report;
}

void *trust_create_frame(int64_t size, int32_t line, int32_t column) {
  void *frame = std::malloc(static_cast<size_t>(size));
  if (frame == nullptr) {
    fail("out of memory", {line, column});
  }
  return frame;
}

void trust_free_frame(void *frame) {
#ifdef __wasm__
  static void *previous = nullptr;
  std::free(std::exchange(previous, frame));
#else
  std::free(frame);
#endif
}

void trust_begin_task(Task *task, void *frame) {
  task->frame = frame;
  task->loop = &loop;
  task->saved = currentContext();
  currentContext().frames = nullptr;
  task->resumer = std::exchange(loop.current, task);
}

void trust_settle_task(uint64_t task, uint64_t error) {
  settle(taskAt(task), reinterpret_cast<void *>(static_cast<uintptr_t>(error)));
}

int32_t trust_finish_task(Task *task, void *error) {
  settle(task, error);
  pauseTask(task);
  if ((task->flags & TaskDetached) != 0) {
    return 1;
  }
  return 0;
}

int32_t trust_detach_task(uint64_t handle) {
  Task *task = taskAt(handle);
  if ((task->flags & TaskDone) == 0) {
    task->flags |= TaskDetached;
    return 0;
  }
  if (task->error != nullptr) {
    reportError(task->error);
  }
  return 1;
}

int32_t trust_claim_task(uint64_t handle) {
  Task *task = taskAt(handle);
  if ((task->flags & TaskClaimed) != 0) {
    return 0;
  }
  task->flags |= TaskClaimed;
  task->loop = &loop;
  return 1;
}

void trust_forget_failure(uint64_t task) {
  unlistFailure(taskAt(task));
}

int32_t trust_await_task(Task *task, int32_t isLibrary, int32_t line, int32_t column) {
  Site site = {line, column};
  if (task->waiter != nullptr) {
    fail("this promise is already being awaited", site);
  }
  if (task->loop != nullptr && task->loop != &loop) {
    fail("this promise belongs to another thread, so it cannot be awaited here", site);
  }
  if ((task->flags & TaskDone) == 0) {
    task->waiter = loop.current;
  } else {
    unlistFailure(task);
    if (isLibrary != 0) {
      return 1;
    }
    enqueue(loop.current);
  }
  pauseTask(loop.current);
  return 0;
}

void trust_run_task(Task *task, int32_t line, int32_t column) {
  Site site = {line, column};
  if (task->waiter != nullptr) {
    fail("this promise is already being awaited", site);
  }
  if (task->loop != nullptr && task->loop != &loop) {
    fail("this promise belongs to another thread, so it cannot be awaited here", site);
  }
  if ((task->flags & TaskDone) == 0) {
    task->waiter = &loop.anchor;
  } else {
    unlistFailure(task);
    enqueue(&loop.anchor);
  }
  if (!runUntil(&loop.anchor)) {
    fail("this await would never end, because nothing is left that could finish it", site);
  }
}

void trust_park_task() {
  pauseTask(loop.current);
}

void trust_finish_thread(uint64_t handle) {
  Task *task = taskAt(handle);
  runUntil(nullptr);
  unlistFailure(task);
  if (loop.failed != nullptr) {
    reportError(loop.failed->error);
  }
  if ((task->flags & TaskDone) == 0) {
    fail("this thread waits for something that would never happen", librarySite());
  }
}

int32_t trust_finish_loop() {
  runUntil(nullptr);
  waitForThreads();
  if (loop.failed != nullptr) {
    reportError(loop.failed->error);
  }
  return 0;
}

int32_t trust_task_signal() {
  return loop.current->signal;
}

void trust_yield_turn() {
  enqueue(loop.current);
}

double trust_create_timer(int32_t repeats) {
  loop.timerIds++;
  if (repeats != 0) {
    loop.intervals.push_back(loop.timerIds);
  }
  return loop.timerIds;
}

void trust_start_timer(double id, double milliseconds) {
  if (!(milliseconds > 0)) {
    milliseconds = 0;
  }
  addTimer({steadyTime() + std::min(milliseconds, 1e15), 0, id, loop.current, nullptr});
  loop.sleepers++;
}

int32_t trust_is_repeating(double id) {
  return std::find(loop.intervals.begin(), loop.intervals.end(), id) != loop.intervals.end();
}

void trust_cancel_timer(double id) {
  loop.intervals.erase(std::remove(loop.intervals.begin(), loop.intervals.end(), id), loop.intervals.end());
  auto entry = std::find_if(loop.timers.begin(), loop.timers.end(),
                            [id](const Timer &timer) { return timer.watch == nullptr && timer.id == id; });
  if (entry == loop.timers.end()) {
    return;
  }
  Task *task = entry->task;
  *entry = loop.timers.back();
  loop.timers.pop_back();
  std::make_heap(loop.timers.begin(), loop.timers.end(), isLater);
  loop.sleepers--;
  wakeTask(task, SignalCancelled);
}

void trust_await_any(const uint64_t *tasks, int64_t count) {
  for (int64_t index = 0; index < count; index++) {
    if ((taskAt(tasks[index])->flags & TaskDone) != 0) {
      enqueue(loop.current);
      return;
    }
  }
  for (int64_t index = 0; index < count; index++) {
    taskAt(tasks[index])->waiter = loop.current;
  }
}

double trust_find_done(const uint64_t *tasks, int64_t count) {
  double found = -1;
  for (int64_t index = 0; index < count; index++) {
    Task *task = taskAt(tasks[index]);
    if (task->waiter == loop.current) {
      task->waiter = nullptr;
    }
    if (found < 0 && (task->flags & TaskDone) != 0) {
      found = static_cast<double>(index);
    }
  }
  return found;
}

}
