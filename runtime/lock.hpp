#pragma once

#include <mutex>

namespace trust {

#ifdef __wasm__

struct Lock {
  void lock() {}
  void unlock() {}
  bool try_lock() {
    return true;
  }
};

using RecursiveLock = Lock;

#else

using Lock = std::mutex;
using RecursiveLock = std::recursive_mutex;

#endif

}
