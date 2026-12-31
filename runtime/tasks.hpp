#pragma once

#include "memory.hpp"

namespace trust {

struct Loop;

struct Task {
  void *frame;
  Task *waiter;
  Task *next;
  Task *previous;
  Task *resumer;
  Loop *loop;
  void *error;
  Context saved;
  uint32_t flags;
  int32_t signal;
};

static_assert(sizeof(Task) <= 12 * sizeof(uint64_t));

struct Watch {
  int descriptor = -1;
  Task *reader = nullptr;
  Task *writer = nullptr;
  double readDeadline = 0;
  double writeDeadline = 0;
  bool isQueued = false;
  bool hearsReads = false;
  bool hearsWrites = false;
  Loop *loop = nullptr;
};

enum Signal : int32_t {
  SignalReady,
  SignalTimeout,
  SignalClosed,
  SignalCancelled,
};

Task *currentTask();
Loop *currentLoop();
void wakeTask(Task *task, int32_t signal);
void closeWatch(Watch *watch);
void interruptWatch(Watch *watch, int32_t signal);
void awaitWatch(Watch *watch, bool writes, double milliseconds);
void beginJob();
void finishJob(Loop *loop, Task *task, int32_t signal);
double steadyTime();

}
