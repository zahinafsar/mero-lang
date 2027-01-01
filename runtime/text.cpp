#include "text.hpp"

#include "system.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

using namespace mero;

namespace {

int64_t sequenceLength(unsigned char lead) {
  if (lead >= 0xF0) {
    return 4;
  }
  if (lead >= 0xE0) {
    return 3;
  }
  if (lead >= 0xC0) {
    return 2;
  }
  return 1;
}

int64_t clampUnit(int64_t position, int64_t length) {
  if (position < 0) {
    return std::max<int64_t>(position + length, 0);
  }
  return std::min(position, length);
}

int32_t decode(const char *data, int64_t remaining) {
  auto byte = [&](int64_t index) { return static_cast<int32_t>(static_cast<unsigned char>(data[index])); };
  int64_t size = sequenceLength(static_cast<unsigned char>(data[0]));
  if (size > remaining) {
    return 0xFFFD;
  }
  if (size == 1) {
    return byte(0);
  }
  if (size == 2) {
    return (byte(0) & 0x1F) << 6 | (byte(1) & 0x3F);
  }
  if (size == 3) {
    return (byte(0) & 0x0F) << 12 | (byte(1) & 0x3F) << 6 | (byte(2) & 0x3F);
  }
  return (byte(0) & 0x07) << 18 | (byte(1) & 0x3F) << 12 | (byte(2) & 0x3F) << 6 | (byte(3) & 0x3F);
}

int64_t toPosition(double value) {
  if (std::isnan(value)) {
    return 0;
  }
  return static_cast<int64_t>(std::clamp(value, -0x1p52, 0x1p52));
}

}

namespace mero {

bool isPlainText(const char *data, int64_t bytes) {
  constexpr uint64_t high = 0x8080808080808080;
  uint64_t word = 0;
  if (bytes < 8) {
    uint64_t seen = 0;
    for (int64_t index = 0; index < bytes; index++) {
      seen |= static_cast<unsigned char>(data[index]);
    }
    return seen < 0x80;
  }
  for (int64_t index = 0; index + 8 <= bytes; index += 8) {
    std::memcpy(&word, data + index, 8);
    if ((word & high) != 0) {
      return false;
    }
  }
  std::memcpy(&word, data + bytes - 8, 8);
  return (word & high) == 0;
}

int64_t excessIn(const char *data, int64_t bytes) {
  if (isPlainText(data, bytes)) {
    return 0;
  }
  int64_t excess = 0;
  for (int64_t index = 0; index < bytes;) {
    int64_t end = std::min(bytes, index + 96);
    int8_t sum = 0;
    for (; index < end; index++) {
      auto byte = static_cast<unsigned char>(data[index]);
      sum = static_cast<int8_t>(sum + static_cast<int8_t>((byte & 0xC0) == 0x80) - static_cast<int8_t>(byte >= 0xF0));
    }
    excess += sum;
  }
  return std::max<int64_t>(excess, 0);
}

int64_t countUnits(const char *data, int64_t bytes) {
  return bytes - excessIn(data, bytes);
}

int64_t findUnit(const char *data, int64_t packed, int64_t unit) {
  int64_t bytes = bytesOf(packed);
  if (excessOf(packed) == 0) {
    return std::min(unit, bytes);
  }
  int64_t offset = 0;
  while (unit > 64 && offset + 64 <= bytes) {
    uint8_t count = 0;
    for (int64_t index = offset; index < offset + 64; index++) {
      auto byte = static_cast<unsigned char>(data[index]);
      count = static_cast<uint8_t>(count + static_cast<uint8_t>((byte & 0xC0) != 0x80) + static_cast<uint8_t>(byte >= 0xF0));
    }
    if (count > unit) {
      break;
    }
    unit -= count;
    offset += 64;
  }
  while (offset < bytes && (static_cast<unsigned char>(data[offset]) & 0xC0) == 0x80) {
    offset++;
  }
  while (unit > 0 && offset < bytes) {
    int64_t size = sequenceLength(static_cast<unsigned char>(data[offset]));
    unit--;
    if (size == 4) {
      unit--;
    }
    offset += size;
  }
  return std::min(offset, bytes);
}

Text packPart(Text part, int64_t whole) {
  if (excessOf(whole) == 0) {
    return part;
  }
  return packText(part);
}

Text packText(Text text) {
  return {text.data, text.length | excessIn(text.data, text.length) << 32};
}

}

extern "C" {

int64_t mero_index_of(const char *data, int64_t length, const char *search, int64_t searchLength, int64_t from);

int64_t mero_pack_text(const char *data, int64_t bytes) {
  return bytes | excessIn(data, bytes) << 32;
}

int64_t mero_pack_part(const char *data, int64_t bytes, int64_t whole) {
  return packPart({data, bytes}, whole).length;
}

int64_t mero_unit_at(const char *data, int64_t packed, int64_t index) {
  if (index < 0 || index >= unitsOf(packed)) {
    return -1;
  }
  if (excessOf(packed) == 0) {
    return static_cast<unsigned char>(data[index]);
  }
  int64_t bytes = bytesOf(packed);
  int64_t offset = findUnit(data, packed, index);
  if (offset > 0) {
    int64_t start = offset - 1;
    while (start > 0 && offset - start < 4 && (static_cast<unsigned char>(data[start]) & 0xC0) == 0x80) {
      start--;
    }
    if (static_cast<unsigned char>(data[start]) >= 0xF0 && countUnits(data, start) + 1 == index) {
      return 0xDC00 + ((decode(data + start, bytes - start) - 0x10000) & 0x3FF);
    }
  }
  if (offset >= bytes) {
    return 0xFFFD;
  }
  int32_t point = decode(data + offset, bytes - offset);
  if (point >= 0x10000) {
    return 0xD800 + ((point - 0x10000) >> 10);
  }
  return point;
}

int32_t mero_point_at(const char *data, int64_t packed, int64_t index) {
  int64_t unit = mero_unit_at(data, packed, index);
  if (unit >= 0xD800 && unit <= 0xDBFF) {
    int64_t offset = findUnit(data, packed, index);
    return decode(data + offset, bytesOf(packed) - offset);
  }
  return static_cast<int32_t>(unit);
}

Text mero_slice_text(const char *data, int64_t packed, int64_t start, int64_t end) {
  int64_t units = unitsOf(packed);
  start = clampUnit(start, units);
  end = clampUnit(end, units);
  if (end <= start) {
    return {data, 0};
  }
  if (excessOf(packed) == 0) {
    return {data + start, end - start};
  }
  int64_t from = findUnit(data, packed, start);
  int64_t to = bytesOf(packed);
  if (end < units) {
    to = from + findUnit(data + from, (to - from) | byteMask + 1, end - countUnits(data, from));
  }
  if (to <= from) {
    return {data, 0};
  }
  return packText({data + from, to - from});
}

int64_t mero_find_text(const char *data, int64_t packed, const char *search, int64_t searchLength, int64_t from) {
  if (excessOf(packed) == 0) {
    return mero_index_of(data, packed, search, searchLength, from);
  }
  int64_t bytes = bytesOf(packed);
  from = std::clamp<int64_t>(from, 0, unitsOf(packed));
  if (searchLength == 0) {
    return from;
  }
  int64_t found = mero_index_of(data, bytes, search, searchLength, findUnit(data, packed, from));
  if (found == -1) {
    return found;
  }
  return countUnits(data, found);
}

double mero_units_before(const char *data, int64_t length, double offset) {
  if (offset < 0) {
    return offset;
  }
  int64_t bytes = std::min(static_cast<int64_t>(offset), length);
  return static_cast<double>(countUnits(data, bytes));
}

double mero_offset_of(const char *data, int64_t length, double unit) {
  int64_t packed = mero_pack_text(data, length);
  if (!(unit <= static_cast<double>(unitsOf(packed)))) {
    return static_cast<double>(length) + 1;
  }
  return static_cast<double>(findUnit(data, packed, std::max<int64_t>(static_cast<int64_t>(unit), 0)));
}

Text mero_cut_text(const char *data, int64_t packed, double start, double end) {
  return mero_slice_text(data, packed, std::max<int64_t>(toPosition(start), 0), std::max<int64_t>(toPosition(end), 0));
}

double mero_code_at(const char *data, int64_t packed, double index) {
  int64_t position = toPosition(index);
  int64_t unit = mero_unit_at(data, packed, position);
  if (unit >= 0xD800 && unit <= 0xDBFF) {
    int64_t offset = findUnit(data, packed, position);
    return decode(data + offset, bytesOf(packed) - offset);
  }
  return static_cast<double>(unit);
}

double mero_find_last(const char *data, int64_t packed, const char *search, int64_t searchPacked, double from) {
  int64_t start = unitsOf(packed);
  if (!std::isnan(from)) {
    start = std::clamp<int64_t>(toPosition(from), 0, start);
  }
  std::string_view text(data, static_cast<size_t>(bytesOf(packed)));
  std::string_view wanted(search, static_cast<size_t>(bytesOf(searchPacked)));
  int64_t offset = findUnit(data, packed, start);
  if (offset > 0 && countUnits(data, offset) > start) {
    offset--;
  }
  size_t found = text.rfind(wanted, static_cast<size_t>(offset));
  if (found == std::string_view::npos) {
    return -1;
  }
  return static_cast<double>(countUnits(data, static_cast<int64_t>(found)));
}

int32_t mero_starts_at(const char *data, int64_t packed, const char *search, int64_t searchPacked, double from) {
  int64_t start = std::clamp<int64_t>(toPosition(from), 0, unitsOf(packed));
  int64_t offset = findUnit(data, packed, start);
  if (excessOf(packed) > 0 && bytesOf(searchPacked) > 0 && countUnits(data, offset) != start) {
    return 0;
  }
  std::string_view text(data + offset, static_cast<size_t>(bytesOf(packed) - offset));
  return static_cast<int32_t>(text.starts_with({search, static_cast<size_t>(bytesOf(searchPacked))}));
}

int32_t mero_ends_at(const char *data, int64_t packed, const char *search, int64_t searchPacked, double end) {
  int64_t offset = findUnit(data, packed, std::clamp<int64_t>(toPosition(end), 0, unitsOf(packed)));
  std::string_view text(data, static_cast<size_t>(offset));
  return static_cast<int32_t>(text.ends_with({search, static_cast<size_t>(bytesOf(searchPacked))}));
}

Text mero_repeat_text(const char *data, int64_t packed, double count) {
  int64_t bytes = bytesOf(packed);
  int64_t times = toPosition(count);
  if (bytes == 0 || times == 0) {
    return {"", 0};
  }
  if (times > maximumLength / bytes) {
    fail("this string is too long", librarySite());
  }
  char *result = allocateText(bytes * times, librarySite());
  for (int64_t index = 0; index < times; index++) {
    std::memcpy(result + index * bytes, data, static_cast<size_t>(bytes));
  }
  return {result, bytes * times | excessOf(packed) * times << 32};
}

Text mero_pad_text(const char *data, int64_t packed, double length, const char *fill, int64_t fillPacked,
                   int32_t isStart) {
  int64_t missing = std::min(toPosition(length), maximumLength + 1) - unitsOf(packed);
  int64_t fillUnits = unitsOf(fillPacked);
  std::string_view text(data, static_cast<size_t>(bytesOf(packed)));
  if (missing <= 0 || fillUnits == 0) {
    return packText(copyText(text));
  }
  std::string_view whole(fill, static_cast<size_t>(bytesOf(fillPacked)));
  Text part = mero_slice_text(fill, fillPacked, 0, missing % fillUnits);
  int64_t padding = missing / fillUnits * static_cast<int64_t>(whole.size()) + bytesOf(part.length);
  int64_t total = padding + static_cast<int64_t>(text.size());
  if (total > maximumLength) {
    fail("this string is too long", librarySite());
  }
  char *result = allocateText(total, librarySite());
  char *cursor = result;
  if (isStart == 0) {
    cursor = std::copy(text.begin(), text.end(), cursor);
  }
  for (int64_t index = 0; index < missing / fillUnits; index++) {
    cursor = std::copy(whole.begin(), whole.end(), cursor);
  }
  cursor = std::copy(part.data, part.data + bytesOf(part.length), cursor);
  if (isStart != 0) {
    std::copy(text.begin(), text.end(), cursor);
  }
  return packPart({result, total}, packed | fillPacked);
}

Text mero_trim_side(const char *data, int64_t packed, int32_t isStart) {
  std::string_view text(data, static_cast<size_t>(bytesOf(packed)));
  if (isStart != 0) {
    text = trimStart(text);
  } else {
    text = trimEnd(text);
  }
  return packPart({text.data(), static_cast<int64_t>(text.size())}, packed);
}

Text mero_code_text(double first, double second) {
  auto letter = static_cast<uint32_t>(first);
  if (second >= 0) {
    letter = 0x10000 + ((letter - 0xD800) << 10) + (static_cast<uint32_t>(second) - 0xDC00);
  }
  if (letter >= 0xD800 && letter <= 0xDFFF) {
    letter = 0xFFFD;
  }
  char bytes[4];
  size_t count = 1;
  if (letter < 0x80) {
    bytes[0] = static_cast<char>(letter);
  } else if (letter < 0x800) {
    bytes[0] = static_cast<char>(0xC0 | letter >> 6);
    count = 2;
  } else if (letter < 0x10000) {
    bytes[0] = static_cast<char>(0xE0 | letter >> 12);
    count = 3;
  } else {
    bytes[0] = static_cast<char>(0xF0 | letter >> 18);
    count = 4;
  }
  for (size_t index = 1; index < count; index++) {
    bytes[index] = static_cast<char>(0x80 | (letter >> (6 * (count - 1 - index)) & 0x3F));
  }
  return packText(copyText({bytes, count}));
}

double mero_unit_count(const char *, int64_t packed) {
  return static_cast<double>(unitsOf(packed));
}

}
