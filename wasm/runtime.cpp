#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <unistd.h>

extern "C" {

void __wasm_call_ctors();

int32_t trust_to_int32(double value) {
  if (!std::isfinite(value)) {
    return 0;
  }
  double rest = std::fmod(value, 4294967296.0);
  return static_cast<int32_t>(static_cast<uint32_t>(static_cast<int64_t>(rest)));
}

void emscripten_notify_memory_growth(size_t) {}

void trust_flush() {
  std::fflush(stdout);
}

int32_t trust_multiply_overflows(int64_t left, int64_t right) {
  int64_t result = 0;
  return __builtin_mul_overflow(left, right, &result);
}

int32_t trust_multiply_overflows_unsigned(uint64_t left, uint64_t right) {
  uint64_t result = 0;
  return __builtin_mul_overflow(left, right, &result);
}

void trust_run(int32_t dataSize, int32_t (*main)()) {
  sbrk(dataSize);
  __wasm_call_ctors();
  std::exit(main());
}

}
