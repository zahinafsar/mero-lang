#include "system.hpp"
#include "text.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

using namespace mero;

namespace {

enum class PartKind : int32_t {
  String,
  Number,
  Float32,
  Signed,
  Unsigned,
  Boolean,
};

struct Part {
  int32_t kind;
  int32_t padding;
  union {
    Text text;
    double number;
    float single;
    int64_t integer;
  };
};

struct Scratch {
  char data[48];
};

class Writer {
public:
  explicit Writer(char *start) : start(start), cursor(start) {}

  void write(const char *data, size_t count) {
    std::memcpy(cursor, data, count);
    cursor += count;
  }

  void write(const char *text) {
    write(text, std::strlen(text));
  }

  void zeros(int count) {
    for (int index = 0; index < count; index++) {
      write("0", 1);
    }
  }

  template <typename Value> void integer(Value value) {
    cursor = std::to_chars(cursor, cursor + 24, value).ptr;
  }

  Text finish() const {
    return {start, cursor - start};
  }

private:
  char *start;
  char *cursor;
};

void writeDigits(Writer &writer, const char *digits, int count, int point) {
  if (count <= point && point <= 21) {
    writer.write(digits, static_cast<size_t>(count));
    writer.zeros(point - count);
    return;
  }
  if (point > 0 && point <= 21) {
    writer.write(digits, static_cast<size_t>(point));
    writer.write(".");
    writer.write(digits + point, static_cast<size_t>(count - point));
    return;
  }
  if (point > -6 && point <= 0) {
    writer.write("0.");
    writer.zeros(-point);
    writer.write(digits, static_cast<size_t>(count));
    return;
  }
  writer.write(digits, 1);
  if (count > 1) {
    writer.write(".");
    writer.write(digits + 1, static_cast<size_t>(count - 1));
  }
  writer.write("e");
  if (point > 0) {
    writer.write("+");
  }
  writer.integer(point - 1);
}

template <typename Value> Text formatFloat(Value value, Scratch &scratch) {
  Writer writer(scratch.data);
  if (std::isnan(value)) {
    writer.write("NaN");
    return writer.finish();
  }
  if (value == 0) {
    writer.write("0");
    return writer.finish();
  }
  if (std::signbit(value)) {
    writer.write("-");
    value = -value;
  }
  if (std::isinf(value)) {
    writer.write("Infinity");
    return writer.finish();
  }

  char buffer[64];
  std::to_chars_result result =
      std::to_chars(buffer, buffer + sizeof(buffer) - 1, value, std::chars_format::scientific);
  *result.ptr = '\0';

  char digits[32];
  int count = 0;
  const char *cursor = buffer;
  while (*cursor != 'e') {
    if (*cursor != '.') {
      digits[count] = *cursor;
      count++;
    }
    cursor++;
  }
  int exponent = std::atoi(cursor + 1);
  writeDigits(writer, digits, count, exponent + 1);
  return writer.finish();
}

Text formatPart(const Part &part, Scratch &scratch) {
  Writer writer(scratch.data);
  switch (static_cast<PartKind>(part.kind)) {
  case PartKind::String:
    return {part.text.data, bytesOf(part.text.length)};
  case PartKind::Number:
    return formatFloat(part.number, scratch);
  case PartKind::Float32:
    return formatFloat(part.single, scratch);
  case PartKind::Signed:
    writer.integer(part.integer);
    return writer.finish();
  case PartKind::Unsigned:
    writer.integer(static_cast<uint64_t>(part.integer));
    return writer.finish();
  case PartKind::Boolean:
    if (part.integer != 0) {
      writer.write("true");
    } else {
      writer.write("false");
    }
    return writer.finish();
  }
  return {};
}

thread_local std::string errorLine;
thread_local bool printsError = false;

void print(Text text) {
  if (printsError) {
    errorLine.append(text.data, static_cast<size_t>(text.length));
    return;
  }
  std::fwrite(text.data, 1, static_cast<size_t>(text.length), stdout);
}

template <typename Value> void printFloat(Value value) {
  if (value == 0 && std::signbit(value)) {
    print({"-0", 2});
    return;
  }
  Scratch scratch;
  print(formatFloat(value, scratch));
}

template <typename Value> void printInteger(Value value) {
  Scratch scratch;
  Writer writer(scratch.data);
  writer.integer(value);
  print(writer.finish());
}

std::string_view viewOf(const char *data, int64_t length) {
  return {data, static_cast<size_t>(length)};
}

void requireTextLength(int64_t length, Site site) {
  if (length > maximumLength) {
    fail("this string is too long", site);
  }
}

int64_t clampPosition(int64_t position, int64_t length) {
  if (position < 0) {
    if (position < -length) {
      return 0;
    }
    return position + length;
  }
  if (position > length) {
    return length;
  }
  return position;
}

int64_t characterLength(const char *data, int64_t remaining) {
  unsigned char lead = static_cast<unsigned char>(data[0]);
  int64_t length = 1;
  if (lead >= 0xF0 && lead < 0xF8) {
    length = 4;
  } else if (lead >= 0xE0 && lead < 0xF0) {
    length = 3;
  } else if (lead >= 0xC0 && lead < 0xE0) {
    length = 2;
  }
  if (length > remaining) {
    return 1;
  }
  for (int64_t index = 1; index < length; index++) {
    if ((static_cast<unsigned char>(data[index]) & 0xC0) != 0x80) {
      return 1;
    }
  }
  return length;
}

size_t leadingSpace(std::string_view text) {
  if (text.empty()) {
    return 0;
  }
  char first = text[0];
  if (first == ' ' || (first >= '\t' && first <= '\r')) {
    return 1;
  }
  if (text.starts_with("\xC2\xA0")) {
    return 2;
  }
  if (text.size() < 3) {
    return 0;
  }
  std::string_view three = text.substr(0, 3);
  bool isSpace = three == "\xE1\x9A\x80" || three == "\xE2\x80\xA8" || three == "\xE2\x80\xA9" ||
                 three == "\xE2\x80\xAF" || three == "\xE2\x81\x9F" || three == "\xE3\x80\x80" ||
                 three == "\xEF\xBB\xBF" || (three >= "\xE2\x80\x80" && three <= "\xE2\x80\x8A");
  if (isSpace) {
    return 3;
  }
  return 0;
}

size_t trailingSpace(std::string_view text) {
  for (size_t size = 1; size <= 3 && size <= text.size(); size++) {
    if (leadingSpace(text.substr(text.size() - size)) == size) {
      return size;
    }
  }
  return 0;
}

std::string_view trim(std::string_view text) {
  return trimEnd(trimStart(text));
}

bool isDecimal(std::string_view text) {
  size_t index = 0;
  auto countDigits = [&]() {
    size_t start = index;
    while (index < text.size() && text[index] >= '0' && text[index] <= '9') {
      index++;
    }
    return index - start;
  };
  if (text[0] == '+' || text[0] == '-') {
    index++;
  }
  size_t digits = countDigits();
  if (index < text.size() && text[index] == '.') {
    index++;
    digits += countDigits();
  }
  if (digits == 0) {
    return false;
  }
  if (index < text.size() && (text[index] | 32) == 'e') {
    index++;
    if (index < text.size() && (text[index] == '+' || text[index] == '-')) {
      index++;
    }
    if (countDigits() == 0) {
      return false;
    }
  }
  return index == text.size();
}

double parseNumber(std::string_view text) {
  text = trim(text);
  if (text.empty()) {
    return 0;
  }
  if (text.size() > 2 && text[0] == '0') {
    char marker = static_cast<char>(text[1] | 32);
    if (marker == 'x') {
      return readRadix(text.substr(2), 16);
    }
    if (marker == 'o') {
      return readRadix(text.substr(2), 8);
    }
    if (marker == 'b') {
      return readRadix(text.substr(2), 2);
    }
  }
  if (text == "Infinity" || text == "+Infinity") {
    return HUGE_VAL;
  }
  if (text == "-Infinity") {
    return -HUGE_VAL;
  }
  if (!isDecimal(text)) {
    return std::nan("");
  }
  return readDecimal(text);
}

Text joinParts(const Text *parts, int64_t count, Site site) {
  int64_t length = 0;
  for (int64_t index = 0; index < count; index++) {
    length += parts[index].length;
    requireTextLength(length, site);
  }
  if (length == 0) {
    return {"", 0};
  }
  char *data = allocateText(length, site);
  char *cursor = data;
  for (int64_t index = 0; index < count; index++) {
    if (parts[index].length > 0) {
      std::memcpy(cursor, parts[index].data, static_cast<size_t>(parts[index].length));
      cursor += parts[index].length;
    }
  }
  return {data, length};
}

template <typename Visit>
void expandReplacement(std::string_view text, size_t position, size_t matchLength, std::string_view replacement,
                       const Visit &visit) {
  size_t index = 0;
  while (index < replacement.size()) {
    size_t dollar = replacement.find('$', index);
    if (dollar == std::string_view::npos || dollar + 1 == replacement.size()) {
      visit(replacement.substr(index));
      return;
    }
    visit(replacement.substr(index, dollar - index));
    char marker = replacement[dollar + 1];
    index = dollar + 2;
    if (marker == '$') {
      visit(std::string_view("$"));
    } else if (marker == '&') {
      visit(text.substr(position, matchLength));
    } else if (marker == '`') {
      visit(text.substr(0, position));
    } else if (marker == '\'') {
      visit(text.substr(position + matchLength));
    } else {
      visit(std::string_view("$"));
      index = dollar + 1;
    }
  }
}

Part readElement(const char *address, PartKind kind, int32_t size) {
  Part part = {};
  part.kind = static_cast<int32_t>(kind);
  if (kind == PartKind::String) {
    std::memcpy(&part.text, address, sizeof(Text));
  } else if (kind == PartKind::Number) {
    std::memcpy(&part.number, address, sizeof(double));
  } else if (kind == PartKind::Float32) {
    std::memcpy(&part.single, address, sizeof(float));
  } else {
    uint64_t bits = 0;
    std::memcpy(&bits, address, static_cast<size_t>(size));
    if (kind == PartKind::Signed) {
      int shift = 64 - size * 8;
      part.integer = static_cast<int64_t>(bits << shift) >> shift;
    } else {
      part.integer = static_cast<int64_t>(bits);
    }
  }
  return part;
}

}

namespace mero {

double readRadix(std::string_view digits, int base) {
  if (digits.empty()) {
    return std::nan("");
  }
  for (char digit : digits) {
    int value = 99;
    if (digit >= '0' && digit <= '9') {
      value = digit - '0';
    } else if ((digit | 32) >= 'a' && (digit | 32) <= 'z') {
      value = (digit | 32) - 'a' + 10;
    }
    if (value >= base) {
      return std::nan("");
    }
  }
  while (digits.size() > 1 && digits[0] == '0') {
    digits.remove_prefix(1);
  }
  __uint128_t result = 0;
  int exponent = 0;
  int shift = 1;
  while (1 << shift < base) {
    shift++;
  }
  for (char digit : digits) {
    int value = digit - '0';
    if (digit > '9') {
      value = (digit | 32) - 'a' + 10;
    }
    if (result >> 120 == 0) {
      result = (result << shift) | static_cast<unsigned>(value);
    } else {
      exponent += shift;
      if (value != 0) {
        result |= 1;
      }
    }
  }
  return std::ldexp(static_cast<double>(result), exponent);
}

std::string_view trimStart(std::string_view text) {
  while (size_t size = leadingSpace(text)) {
    text.remove_prefix(size);
  }
  return text;
}

std::string_view trimEnd(std::string_view text) {
  while (size_t size = trailingSpace(text)) {
    text.remove_suffix(size);
  }
  return text;
}

std::string formatNumber(double value) {
  Scratch scratch;
  Text text = formatFloat(value, scratch);
  return {text.data, static_cast<size_t>(text.length)};
}

}

extern "C" {

void mero_print_number(double value) {
  printFloat(value);
}

void mero_print_float32(float value) {
  printFloat(value);
}

void mero_print_signed(int64_t value) {
  printInteger(value);
}

void mero_print_unsigned(uint64_t value) {
  printInteger(value);
}

void mero_print_boolean(int32_t value) {
  if (value != 0) {
    print({"true", 4});
  } else {
    print({"false", 5});
  }
}

void mero_print_string(const char *data, int64_t length) {
  print({data, length});
}

void mero_print_part(const Part *part) {
  Scratch scratch;
  print(formatPart(*part, scratch));
}

void mero_print_space() {
  print({" ", 1});
}

void mero_lock_output() {
#ifdef _WIN32
  _lock_file(stdout);
#elif !defined(__wasm__)
  flockfile(stdout);
#endif
}

void mero_unlock_output() {
#ifdef _WIN32
  _unlock_file(stdout);
#elif !defined(__wasm__)
  funlockfile(stdout);
#endif
}

void mero_print_error() {
  printsError = true;
}

void mero_print_newline() {
  print({"\n", 1});
  if (printsError) {
    printsError = false;
    std::fflush(stdout);
    std::fwrite(errorLine.data(), 1, errorLine.size(), stderr);
    errorLine.clear();
  }
}

double mero_power(double base, double exponent) {
  if (std::isnan(exponent) || (std::isinf(exponent) && std::fabs(base) == 1)) {
    return std::nan("");
  }
  return std::pow(base, exponent);
}

int32_t mero_string_compare(const char *left, int64_t leftLength, const char *right, int64_t rightLength) {
  size_t shared = static_cast<size_t>(std::min(leftLength, rightLength));
  size_t index = static_cast<size_t>(std::mismatch(left, left + shared, right).first - left);
  if (index == shared) {
    return static_cast<int32_t>(leftLength > rightLength) - static_cast<int32_t>(leftLength < rightLength);
  }
  auto first = static_cast<unsigned char>(left[index]);
  auto second = static_cast<unsigned char>(right[index]);
  if (std::max(first, second) >= 0xF0 && std::min(first, second) >= 0xEE && std::min(first, second) < 0xF0) {
    std::swap(first, second);
  }
  return static_cast<int32_t>(first) - static_cast<int32_t>(second);
}

Text mero_join(const Part *parts, int64_t count, int32_t line, int32_t column) {
  auto *texts = static_cast<Text *>(alloca(static_cast<size_t>(count) * sizeof(Text)));
  auto *scratch = static_cast<Scratch *>(alloca(static_cast<size_t>(count) * sizeof(Scratch)));
  int64_t excess = 0;
  for (int64_t index = 0; index < count; index++) {
    texts[index] = formatPart(parts[index], scratch[index]);
    if (parts[index].kind == static_cast<int32_t>(PartKind::String)) {
      excess += excessOf(parts[index].text.length);
    }
  }
  Text result = joinParts(texts, count, {line, column});
  result.length |= excess << 32;
  return result;
}

Text mero_view(char *data, int64_t length, int64_t elementSize, int64_t start, int64_t end) {
  start = clampPosition(start, length);
  end = clampPosition(end, length);
  if (end < start) {
    end = start;
  }
  if (start == end) {
    return {data, 0};
  }
  return {data + start * elementSize, end - start};
}

Text mero_trim(const char *data, int64_t length) {
  std::string_view result = trim(viewOf(data, length));
  return {result.data(), static_cast<int64_t>(result.size())};
}

int64_t mero_index_of(const char *data, int64_t length, const char *search, int64_t searchLength, int64_t from) {
  if (from < 0) {
    from = 0;
  }
  if (from > length) {
    from = length;
  }
  if (searchLength == 0) {
    return from;
  }
  if (searchLength > length - from) {
    return -1;
  }
#ifdef _WIN32
  size_t position = viewOf(data, length).find(viewOf(search, searchLength), static_cast<size_t>(from));
  if (position == std::string_view::npos) {
    return -1;
  }
  return static_cast<int64_t>(position);
#else
  const void *found = memmem(data + from, static_cast<size_t>(length - from), search, static_cast<size_t>(searchLength));
  if (found == nullptr) {
    return -1;
  }
  return static_cast<const char *>(found) - data;
#endif
}

int32_t mero_starts_with(const char *data, int64_t length, const char *search, int64_t searchLength) {
  return viewOf(data, length).starts_with(viewOf(search, searchLength));
}

int32_t mero_ends_with(const char *data, int64_t length, const char *search, int64_t searchLength) {
  return viewOf(data, length).ends_with(viewOf(search, searchLength));
}

int64_t mero_character_length(const char *data, int64_t remaining) {
  return characterLength(data, remaining);
}

double mero_parse_number(const char *data, int64_t length) {
  return parseNumber(viewOf(data, length));
}

Array *mero_split(const char *data, int64_t length, const char *separator, int64_t separatorLength,
                   int32_t isKept, int32_t line, int32_t column) {
  int64_t count = 0;
  if (separatorLength == 0) {
    for (int64_t offset = 0; offset < length; offset += characterLength(data + offset, length - offset)) {
      count++;
    }
  } else {
    count = 1;
    int64_t offset = mero_index_of(data, length, separator, separatorLength, 0);
    while (offset != -1) {
      count++;
      offset = mero_index_of(data, length, separator, separatorLength, offset + separatorLength);
    }
  }
  Array *array = nullptr;
  if (isKept != 0) {
    array = createArrayWithText(count, sizeof(Text), data, length, {line, column});
    data = reinterpret_cast<const char *>(array + 1);
  } else {
    array = createArray(count, sizeof(Text), false, {line, column});
  }
  auto *parts = reinterpret_cast<Text *>(array->data);
  int64_t whole = packText({data, length}).length;
  int64_t start = 0;
  for (int64_t index = 0; index < count; index++) {
    int64_t end = length;
    if (separatorLength == 0) {
      end = start + characterLength(data + start, length - start);
    } else if (index + 1 < count) {
      end = mero_index_of(data, length, separator, separatorLength, start);
    }
    parts[index] = packPart({data + start, end - start}, whole);
    start = end + separatorLength;
  }
  return array;
}

Text mero_replace(const char *data, int64_t length, const char *search, int64_t searchLength, const char *replacement,
                   int64_t replacementLength, int32_t line, int32_t column) {
  Site site = {line, column};
  std::string_view text = viewOf(data, length);
  int64_t position = mero_index_of(data, length, search, searchLength, 0);
  if (position == -1) {
    Text whole = {data, length};
    return joinParts(&whole, 1, site);
  }
  size_t offset = static_cast<size_t>(position);
  size_t matchLength = static_cast<size_t>(searchLength);
  std::string_view pattern = viewOf(replacement, replacementLength);
  int64_t total = length - searchLength;
  expandReplacement(text, offset, matchLength, pattern, [&](std::string_view piece) {
    total += static_cast<int64_t>(piece.size());
    requireTextLength(total, site);
  });
  if (total == 0) {
    return {"", 0};
  }
  char *result = allocateText(total, site);
  char *cursor = result;
  auto append = [&](std::string_view piece) {
    if (!piece.empty()) {
      std::memcpy(cursor, piece.data(), piece.size());
      cursor += piece.size();
    }
  };
  append(text.substr(0, offset));
  expandReplacement(text, offset, matchLength, pattern, append);
  append(text.substr(offset + matchLength));
  return {result, total};
}

Text mero_join_array(const char *data, int64_t length, int32_t kind, int32_t elementSize, const char *separator,
                      int64_t separatorLength, int32_t line, int32_t column) {
  Site site = {line, column};
  PartKind partKind = static_cast<PartKind>(kind);
  Scratch scratch;
  int64_t excess = excessIn(separator, separatorLength) * std::max<int64_t>(length - 1, 0);
  int64_t total = 0;
  for (int64_t index = 0; index < length; index++) {
    if (index > 0) {
      total += separatorLength;
    }
    Part part = readElement(data + index * elementSize, partKind, elementSize);
    if (partKind == PartKind::String) {
      excess += excessOf(part.text.length);
    }
    total += formatPart(part, scratch).length;
    requireTextLength(total, site);
  }
  if (total == 0) {
    return {"", 0};
  }
  char *result = allocateText(total, site);
  Writer writer(result);
  for (int64_t index = 0; index < length; index++) {
    if (index > 0 && separatorLength > 0) {
      writer.write(separator, static_cast<size_t>(separatorLength));
    }
    Text text = formatPart(readElement(data + index * elementSize, partKind, elementSize), scratch);
    if (text.length > 0) {
      writer.write(text.data, static_cast<size_t>(text.length));
    }
  }
  return {result, total | excess << 32};
}

}
