#include "system.hpp"

#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <string_view>
#include <vector>

#ifndef _WIN32
#include <sys/random.h>
#else
#include "windows.hpp"
#include <bcrypt.h>
#endif
#include <sys/time.h>
#include <unistd.h>

namespace trust {

double readDecimal(std::string_view text) {
  constexpr double powers[] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
                               1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
  constexpr uint64_t largestExact = uint64_t{1} << 53;
  size_t index = 0;
  bool isNegative = text.starts_with('-');
  if (isNegative || text.starts_with('+')) {
    index++;
  }
  uint64_t digits = 0;
  size_t decimals = 0;
  bool hasPoint = false;
  bool isShort = text.size() - index <= 19;
  while (isShort && index < text.size()) {
    char character = text[index++];
    if (character == '.' && !hasPoint) {
      hasPoint = true;
    } else if (character >= '0' && character <= '9') {
      digits = digits * 10 + static_cast<uint64_t>(character - '0');
      decimals += static_cast<size_t>(hasPoint);
    } else {
      isShort = false;
    }
  }
  if (!isShort || digits > largestExact) {
    return std::strtod(std::string(text).c_str(), nullptr);
  }
  double value = static_cast<double>(digits) / powers[decimals];
  if (isNegative) {
    return -value;
  }
  return value;
}

}

using namespace trust;

extern "C" [[noreturn]] void trust_panic_with(const char *message, int64_t length);

namespace {

thread_local uint64_t randomState[4];
thread_local bool isSeeded = false;

void fillRandom(void *target, size_t size) {
#ifdef _WIN32
  bool isFilled = BCryptGenRandom(nullptr, static_cast<PUCHAR>(target), static_cast<ULONG>(size),
                                  BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
  bool isFilled = getentropy(target, size) == 0;
#endif
  if (!isFilled) {
    std::string_view message = "the operating system gave no random numbers";
    trust_panic_with(message.data(), static_cast<int64_t>(message.size()));
  }
}

uint64_t nextRandom() {
  if (!isSeeded) {
    fillRandom(randomState, sizeof(randomState));
    randomState[0] |= 1;
    isSeeded = true;
  }
  uint64_t result = std::rotl(randomState[0] + randomState[3], 23) + randomState[0];
  uint64_t shifted = randomState[1] << 17;
  randomState[2] ^= randomState[0];
  randomState[3] ^= randomState[1];
  randomState[1] ^= randomState[2];
  randomState[0] ^= randomState[3];
  randomState[2] ^= shifted;
  randomState[3] = std::rotl(randomState[3], 45);
  return result;
}

int32_t toInt32(double value) {
  if (!std::isfinite(value)) {
    return 0;
  }
  double rest = std::fmod(std::trunc(value), 4294967296.0);
  return static_cast<int32_t>(static_cast<uint32_t>(static_cast<int64_t>(rest)));
}

tm localParts(double milliseconds) {
  auto seconds = static_cast<time_t>(std::floor(milliseconds / 1000));
  tm parts = {};
#ifdef _WIN32
  seconds = std::max<time_t>(seconds, 0);
  localtime_s(&parts, &seconds);
#else
  localtime_r(&seconds, &parts);
#endif
  return parts;
}

}

extern "C" {

int32_t trust_to_int32(double value) {
  return toInt32(value);
}

double trust_floor(double value) {
  return std::floor(value);
}

double trust_ceil(double value) {
  return std::ceil(value);
}

double trust_trunc(double value) {
  return std::trunc(value);
}

double trust_abs(double value) {
  return std::fabs(value);
}

double trust_sqrt(double value) {
  return std::sqrt(value);
}

double trust_minimum(double left, double right) {
  if (std::isnan(left) || std::isnan(right)) {
    return std::nan("");
  }
  if (left == right) {
    if (std::signbit(left)) {
      return left;
    }
    return right;
  }
  return std::fmin(left, right);
}

double trust_maximum(double left, double right) {
  if (std::isnan(left) || std::isnan(right)) {
    return std::nan("");
  }
  if (left == right) {
    if (std::signbit(left)) {
      return right;
    }
    return left;
  }
  return std::fmax(left, right);
}

double trust_cbrt(double value) {
  double root = std::cbrt(value);
#ifdef __GLIBC__
  double whole = std::round(root);
  if (whole * whole * whole == value) {
    return whole;
  }
#endif
  return root;
}

double trust_sin(double value) {
  return std::sin(value);
}

double trust_cos(double value) {
  return std::cos(value);
}

double trust_tan(double value) {
  return std::tan(value);
}

double trust_asin(double value) {
  return std::asin(value);
}

double trust_acos(double value) {
  return std::acos(value);
}

double trust_atan(double value) {
  return std::atan(value);
}

double trust_atan2(double y, double x) {
  return std::atan2(y, x);
}

double trust_sinh(double value) {
  return std::sinh(value);
}

double trust_cosh(double value) {
  return std::cosh(value);
}

double trust_tanh(double value) {
  return std::tanh(value);
}

double trust_asinh(double value) {
  return std::asinh(value);
}

double trust_acosh(double value) {
  return std::acosh(value);
}

double trust_atanh(double value) {
  return std::atanh(value);
}

double trust_exp(double value) {
  return std::exp(value);
}

double trust_expm1(double value) {
  return std::expm1(value);
}

double trust_log(double value) {
  return std::log(value);
}

double trust_log2(double value) {
  return std::log2(value);
}

double trust_log10(double value) {
  return std::log10(value);
}

double trust_log1p(double value) {
  return std::log1p(value);
}

double trust_fround(double value) {
  return static_cast<float>(value);
}

double trust_imul(double left, double right) {
  return static_cast<int32_t>(static_cast<uint32_t>(toInt32(left)) * static_cast<uint32_t>(toInt32(right)));
}

double trust_clz32(double value) {
  return std::countl_zero(static_cast<uint32_t>(toInt32(value)));
}

double trust_random_unit() {
  return static_cast<double>(nextRandom() >> 11) * 0x1.0p-53;
}

double trust_random_below(double limit) {
  auto range = static_cast<uint64_t>(limit);
  uint64_t threshold = (0 - range) % range;
  while (true) {
    uint64_t value = 0;
    fillRandom(&value, sizeof(value));
    if (value >= threshold) {
      return static_cast<double>(value % range);
    }
  }
}

Array *trust_random_block(int32_t count) {
  Array *array = createArray(count, 1, false, librarySite());
  for (int64_t start = 0; start < count; start += 256) {
    size_t size = 256;
    if (count - start < 256) {
      size = static_cast<size_t>(count - start);
    }
    fillRandom(array->data + start, size);
  }
  return array;
}

double trust_current_time() {
  timeval now = {};
  gettimeofday(&now, nullptr);
  return static_cast<double>(now.tv_sec) * 1000 + static_cast<double>(now.tv_usec / 1000);
}

double trust_monotonic_time() {
  timespec now = {};
  clock_gettime(CLOCK_MONOTONIC, &now);
  return static_cast<double>(now.tv_sec) * 1000 + static_cast<double>(now.tv_nsec) / 1e6;
}

double trust_zone_offset(double milliseconds) {
#ifdef _WIN32
  tm parts = localParts(milliseconds);
  double seconds = std::max(std::floor(milliseconds / 1000), 0.0);
  return (static_cast<double>(_mkgmtime(&parts)) - seconds) * 1000;
#else
  return static_cast<double>(localParts(milliseconds).tm_gmtoff) * 1000;
#endif
}

double trust_zone_offset_of_local(double milliseconds) {
  double before = trust_zone_offset(milliseconds - 86400000);
  double after = trust_zone_offset(milliseconds + 86400000);
  bool fitsBefore = trust_zone_offset(milliseconds - before) == before;
  bool fitsAfter = trust_zone_offset(milliseconds - after) == after;
  if (!fitsBefore && fitsAfter) {
    return after;
  }
  return before;
}

Text trust_zone_name(double milliseconds) {
  tm parts = localParts(milliseconds);
#ifdef _WIN32
  char name[128] = {};
  size_t size = 0;
  _get_tzname(&size, name, sizeof(name), parts.tm_isdst > 0);
  return copyText(name);
#else
  if (parts.tm_zone == nullptr) {
    return staticText("UTC");
  }
  return copyText(parts.tm_zone);
#endif
}

}
