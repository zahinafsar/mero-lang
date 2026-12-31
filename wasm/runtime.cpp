#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <errno.h>
#include <sys/types.h>
#include <unistd.h>

extern "C" {

int __syscall_chdir(const char *) {
  return -ENOTSUP;
}

int __syscall_chmod(const char *, mode_t) {
  return -ENOTSUP;
}

int __syscall_getcwd(char *, size_t) {
  return -ENOTSUP;
}

int __syscall_getdents64(int, void *, size_t) {
  return -ENOTSUP;
}

int __syscall_readlinkat(int, const char *, char *, size_t) {
  return -ENOTSUP;
}

int __syscall_renameat(int, const char *, int, const char *) {
  return -ENOTSUP;
}

int __syscall_rmdir(const char *) {
  return -ENOTSUP;
}

int __syscall_symlinkat(const char *, int, const char *) {
  return -ENOTSUP;
}

int __syscall_unlinkat(int, const char *, int) {
  return -ENOTSUP;
}

void __wasm_call_ctors();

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
