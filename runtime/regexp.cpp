#include "pattern.hpp"
#include "system.hpp"

#include <algorithm>

using namespace trust;

namespace {

thread_local std::string patternProblem;

Pattern &patternOf(uint64_t handle) {
  return *reinterpret_cast<Pattern *>(static_cast<uintptr_t>(handle));
}

}

extern "C" {

uint64_t trust_compile_pattern(const char *source, int64_t length, const char *flags, int64_t flagsLength) {
  auto *pattern = new Pattern({source, static_cast<size_t>(length)}, {flags, static_cast<size_t>(flagsLength)});
  patternProblem = pattern->problem;
  if (!patternProblem.empty()) {
    delete pattern;
    return 0;
  }
  return reinterpret_cast<uintptr_t>(pattern);
}

Text trust_find_pattern_problem() {
  return copyText(patternProblem);
}

void trust_free_pattern(uint64_t handle) {
  delete &patternOf(handle);
}

int32_t trust_match_pattern(uint64_t handle, const char *text, int64_t length, double from) {
  if (!(from >= 0) || from > static_cast<double>(length)) {
    return 0;
  }
  return patternOf(handle).find({text, static_cast<size_t>(length)}, static_cast<size_t>(from));
}

int32_t trust_match_start(uint64_t handle, int32_t group) {
  const Pattern &pattern = patternOf(handle);
  if (pattern.registers[static_cast<size_t>(group) * 2 + 1] == -1) {
    return -1;
  }
  return static_cast<int32_t>(pattern.registers[static_cast<size_t>(group) * 2]);
}

int32_t trust_match_end(uint64_t handle, int32_t group) {
  return static_cast<int32_t>(patternOf(handle).registers[static_cast<size_t>(group) * 2 + 1]);
}

int32_t trust_pattern_groups(uint64_t handle) {
  return static_cast<int32_t>(patternOf(handle).groupCount);
}

int32_t trust_find_group(uint64_t handle, const char *name, int64_t length) {
  const std::vector<std::string> &names = patternOf(handle).names;
  auto found = std::find(names.begin() + 1, names.end(), std::string_view(name, static_cast<size_t>(length)));
  if (found == names.end()) {
    return -1;
  }
  return static_cast<int32_t>(found - names.begin());
}

double trust_next_position(const char *text, int64_t length, double position) {
  auto offset = static_cast<int64_t>(position) + 1;
  while (offset < length && (static_cast<unsigned char>(text[offset]) & 0xC0) == 0x80) {
    offset++;
  }
  return static_cast<double>(offset);
}

Text trust_replace_pattern(uint64_t handle, const char *data, int64_t length, const char *replacement,
                           int64_t replacementLength, int32_t replacesAll) {
  Pattern &pattern = patternOf(handle);
  std::string_view text(data, static_cast<size_t>(length));
  std::string_view value(replacement, static_cast<size_t>(replacementLength));
  std::string result;
  size_t copied = 0;
  size_t from = 0;
  auto group = [&](size_t index) -> std::string_view {
    int64_t end = pattern.registers[index * 2 + 1];
    if (end == -1) {
      return {};
    }
    int64_t start = pattern.registers[index * 2];
    return text.substr(static_cast<size_t>(start), static_cast<size_t>(end - start));
  };
  while (from <= text.size() && pattern.find(text, from)) {
    auto start = static_cast<size_t>(pattern.registers[0]);
    auto end = static_cast<size_t>(pattern.registers[1]);
    result += text.substr(copied, start - copied);
    size_t index = 0;
    while (index < value.size()) {
      size_t dollar = std::min(value.find('$', index), value.size());
      result += value.substr(index, dollar - index);
      if (dollar + 1 >= value.size()) {
        result += value.substr(dollar);
        break;
      }
      char marker = value[dollar + 1];
      index = dollar + 2;
      if (marker == '$') {
        result += '$';
      } else if (marker == '&') {
        result += text.substr(start, end - start);
      } else if (marker == '`') {
        result += text.substr(0, start);
      } else if (marker == '\'') {
        result += text.substr(end);
      } else if (marker >= '0' && marker <= '9') {
        size_t number = static_cast<size_t>(marker - '0');
        if (index < value.size() && value[index] >= '0' && value[index] <= '9') {
          size_t longer = number * 10 + static_cast<size_t>(value[index] - '0');
          if (longer > 0 && longer < pattern.groupCount) {
            number = longer;
            index++;
          }
        }
        if (number > 0 && number < pattern.groupCount) {
          result += group(number);
        } else {
          result += value.substr(dollar, index - dollar);
        }
      } else if (marker == '<' && std::any_of(pattern.names.begin(), pattern.names.end(),
                                              [](const std::string &name) { return !name.empty(); }) &&
                 value.find('>', index) != std::string_view::npos) {
        size_t close = value.find('>', index);
        std::string_view name = value.substr(index, close - index);
        auto found = std::find(pattern.names.begin() + 1, pattern.names.end(), name);
        if (found != pattern.names.end() && !name.empty()) {
          result += group(static_cast<size_t>(found - pattern.names.begin()));
        }
        index = close + 1;
      } else {
        result += '$';
        index = dollar + 1;
      }
    }
    copied = end;
    if (replacesAll == 0) {
      break;
    }
    from = end;
    if (end == start) {
      from = static_cast<size_t>(trust_next_position(data, length, static_cast<double>(end)));
    }
  }
  result += text.substr(copied);
  return copyText(result);
}

}
