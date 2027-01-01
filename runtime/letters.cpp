#include "system.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

using namespace mero;

namespace {

struct CaseRange {
  uint32_t start;
  uint32_t end;
  int32_t offset;
  uint32_t step;
};

struct Expansion {
  uint32_t letter;
  char32_t parts[4];
};

struct Decomposition {
  uint32_t letter;
  uint16_t start;
  uint16_t count;
};

struct Composition {
  uint32_t first;
  uint32_t second;
  uint32_t result;
};

struct MarkRange {
  uint32_t start;
  uint32_t end;
  uint8_t order;
};

struct Weight {
  uint32_t letter;
  uint16_t primary;
  uint8_t secondary;
  uint8_t tertiary;
};

#include "letters.inc"

constexpr uint32_t syllableStart = 0xAC00;
constexpr uint32_t syllableCount = 11172;
constexpr uint32_t leadStart = 0x1100;
constexpr uint32_t vowelStart = 0x1161;
constexpr uint32_t tailStart = 0x11A7;

using Letters = std::u32string;

char32_t readLetter(std::string_view text, size_t &offset) {
  auto byte = [&](size_t index) { return static_cast<unsigned char>(text[index]); };
  unsigned char lead = byte(offset);
  size_t count = 0;
  char32_t letter = lead;
  if (lead >= 0xF0 && lead < 0xF8) {
    count = 3;
    letter = lead & 0x07;
  } else if (lead >= 0xE0 && lead < 0xF0) {
    count = 2;
    letter = lead & 0x0F;
  } else if (lead >= 0xC0 && lead < 0xE0) {
    count = 1;
    letter = lead & 0x1F;
  } else if (lead >= 0x80) {
    offset++;
    return 0xFFFD;
  }
  if (offset + count >= text.size() + static_cast<size_t>(count == 0)) {
    offset = text.size();
    return 0xFFFD;
  }
  for (size_t index = 1; index <= count; index++) {
    letter = letter << 6 | (byte(offset + index) & 0x3F);
  }
  offset += count + 1;
  return letter;
}

void writeLetter(std::string &text, char32_t letter) {
  if (letter < 0x80) {
    text += static_cast<char>(letter);
  } else if (letter < 0x800) {
    text += static_cast<char>(0xC0 | letter >> 6);
    text += static_cast<char>(0x80 | (letter & 0x3F));
  } else if (letter < 0x10000) {
    text += static_cast<char>(0xE0 | letter >> 12);
    text += static_cast<char>(0x80 | (letter >> 6 & 0x3F));
    text += static_cast<char>(0x80 | (letter & 0x3F));
  } else {
    text += static_cast<char>(0xF0 | letter >> 18);
    text += static_cast<char>(0x80 | (letter >> 12 & 0x3F));
    text += static_cast<char>(0x80 | (letter >> 6 & 0x3F));
    text += static_cast<char>(0x80 | (letter & 0x3F));
  }
}

template <typename Entry, size_t Count> const Entry *findEntry(const Entry (&entries)[Count], uint32_t letter) {
  const Entry *found = std::lower_bound(std::begin(entries), std::end(entries), letter,
                                        [](const Entry &entry, uint32_t wanted) { return entry.letter < wanted; });
  if (found == std::end(entries) || found->letter != letter) {
    return nullptr;
  }
  return found;
}

template <size_t Count> char32_t convertCase(const CaseRange (&ranges)[Count], char32_t letter) {
  const CaseRange *range = std::lower_bound(std::begin(ranges), std::end(ranges), letter,
                                            [](const CaseRange &entry, char32_t wanted) { return entry.end < wanted; });
  if (range == std::end(ranges) || letter < range->start || (letter - range->start) % range->step != 0) {
    return letter;
  }
  return static_cast<char32_t>(static_cast<int32_t>(letter) + range->offset);
}

char32_t upperLetter(char32_t letter) {
  if (letter < 0x80) {
    if (letter >= 'a' && letter <= 'z') {
      return letter - 32;
    }
    return letter;
  }
  return convertCase(upperRanges, letter);
}

char32_t lowerLetter(char32_t letter) {
  if (letter < 0x80) {
    if (letter >= 'A' && letter <= 'Z') {
      return letter + 32;
    }
    return letter;
  }
  return convertCase(lowerRanges, letter);
}

uint8_t markOrder(char32_t letter) {
  if (letter < 0x300) {
    return 0;
  }
  const MarkRange *range = std::lower_bound(std::begin(markRanges), std::end(markRanges), letter,
                                            [](const MarkRange &entry, char32_t wanted) { return entry.end < wanted; });
  if (range == std::end(markRanges) || letter < range->start) {
    return 0;
  }
  return range->order;
}

bool isCased(char32_t letter) {
  return lowerLetter(letter) != letter || upperLetter(letter) != letter || findEntry(upperExpansions, letter) != nullptr;
}

bool isIgnoredByCase(char32_t letter) {
  return letter == '\'' || letter == '.' || letter == ':' || letter == '^' || letter == '`' || letter == 0xAD ||
         letter == 0xB7 || letter == 0x2019 || letter == 0x200D || markOrder(letter) != 0;
}

bool endsWord(std::string_view text, size_t start, size_t end) {
  bool isAfterLetter = false;
  size_t offset = 0;
  while (offset < start) {
    char32_t letter = readLetter(text, offset);
    if (!isIgnoredByCase(letter)) {
      isAfterLetter = isCased(letter);
    }
  }
  while (isAfterLetter && end < text.size()) {
    char32_t letter = readLetter(text, end);
    if (!isIgnoredByCase(letter)) {
      return !isCased(letter);
    }
  }
  return isAfterLetter;
}

void decompose(Letters &result, char32_t letter) {
  if (letter < 0x80) {
    result += letter;
    return;
  }
  if (letter >= syllableStart && letter < syllableStart + syllableCount) {
    uint32_t index = letter - syllableStart;
    result += leadStart + index / 588;
    result += vowelStart + index % 588 / 28;
    if (index % 28 != 0) {
      result += tailStart + index % 28;
    }
    return;
  }
  if (const Decomposition *entry = findEntry(decompositions, letter)) {
    result.append(decomposedLetters + entry->start, entry->count);
    return;
  }
  result += letter;
}

Letters decomposeText(std::string_view text) {
  Letters letters;
  size_t offset = 0;
  while (offset < text.size()) {
    decompose(letters, readLetter(text, offset));
  }
  size_t start = 0;
  while (start < letters.size()) {
    if (markOrder(letters[start]) == 0) {
      start++;
      continue;
    }
    size_t end = start;
    while (end < letters.size() && markOrder(letters[end]) != 0) {
      end++;
    }
    std::stable_sort(letters.begin() + static_cast<ptrdiff_t>(start), letters.begin() + static_cast<ptrdiff_t>(end),
                     [](char32_t left, char32_t right) { return markOrder(left) < markOrder(right); });
    start = end;
  }
  return letters;
}

char32_t composePair(char32_t first, char32_t second) {
  if (first >= leadStart && first < leadStart + 19 && second >= vowelStart && second < vowelStart + 21) {
    return syllableStart + ((first - leadStart) * 21 + second - vowelStart) * 28;
  }
  if (first >= syllableStart && first < syllableStart + syllableCount && (first - syllableStart) % 28 == 0 &&
      second > tailStart && second < tailStart + 28) {
    return first + second - tailStart;
  }
  const Composition *found =
      std::lower_bound(std::begin(compositions), std::end(compositions), std::pair(first, second),
                       [](const Composition &entry, const std::pair<char32_t, char32_t> &wanted) {
                         return std::pair<char32_t, char32_t>(entry.first, entry.second) < wanted;
                       });
  if (found != std::end(compositions) && found->first == first && found->second == second) {
    return found->result;
  }
  return 0;
}

void compose(Letters &letters) {
  size_t length = 0;
  size_t base = letters.size();
  uint8_t last = 0;
  for (char32_t letter : letters) {
    uint8_t order = markOrder(letter);
    bool isBlocked = base >= length || (length > base + 1 && last >= order);
    if (base < length && !isBlocked) {
      if (char32_t joined = composePair(letters[base], letter)) {
        letters[base] = joined;
        continue;
      }
    }
    if (order == 0) {
      base = length;
    }
    last = order;
    letters[length] = letter;
    length++;
  }
  letters.resize(length);
}

struct SortKey {
  std::vector<uint64_t> primary;
  std::vector<uint8_t> secondary;
  std::vector<uint8_t> tertiary;
  std::vector<uint8_t> letterCase;
};

void addWeight(SortKey &key, char32_t letter) {
  if (const Expansion *expansion = findEntry(sortingExpansions, letter)) {
    for (char32_t part : expansion->parts) {
      if (part != 0) {
        addWeight(key, part);
      }
    }
    key.tertiary.back() = static_cast<uint8_t>(key.tertiary.back() + 1);
    return;
  }
  const Weight *weight = findEntry(sortingWeights, letter);
  if (weight == nullptr) {
    if (letter >= 0x20 && !(letter >= 0x7F && letter < 0xA0)) {
      key.primary.push_back(static_cast<uint64_t>(highestWeight) + 1 + letter);
      key.secondary.push_back(0);
      key.tertiary.push_back(0);
      key.letterCase.push_back(0);
    }
    return;
  }
  if (weight->primary != 0) {
    key.primary.push_back(weight->primary);
  }
  key.secondary.push_back(weight->secondary);
  key.tertiary.push_back(weight->tertiary);
  key.letterCase.push_back(static_cast<uint8_t>(upperLetter(letter) == letter && lowerLetter(letter) != letter));
}

bool isDigit(char32_t letter) {
  return letter >= '0' && letter <= '9';
}

SortKey sortKey(std::string_view text, bool isNumeric) {
  SortKey key;
  Letters letters = decomposeText(text);
  size_t index = 0;
  while (index < letters.size()) {
    if (!isNumeric || !isDigit(letters[index])) {
      addWeight(key, letters[index]);
      index++;
      continue;
    }
    while (index + 1 < letters.size() && letters[index] == '0' && isDigit(letters[index + 1])) {
      index++;
    }
    size_t end = index;
    while (end < letters.size() && isDigit(letters[end])) {
      end++;
    }
    key.primary.push_back(digitWeight);
    key.primary.push_back(end - index);
    for (; index < end; index++) {
      key.primary.push_back(letters[index]);
    }
    key.secondary.push_back(0);
    key.tertiary.push_back(0);
    key.letterCase.push_back(0);
  }
  return key;
}

template <typename Values> int32_t compareValues(const Values &left, const Values &right) {
  if (left < right) {
    return -1;
  }
  return static_cast<int32_t>(right < left);
}

bool isPlain(std::string_view text) {
  return std::all_of(text.begin(), text.end(), [](char byte) { return static_cast<unsigned char>(byte) < 0x80; });
}

Text createPacked(std::string_view text) {
  return packText(copyText(text));
}

std::string_view viewPacked(const char *data, int64_t packed) {
  return {data, static_cast<size_t>(bytesOf(packed))};
}

}

namespace mero {

std::string foldName(std::string_view text) {
  Letters lowered;
  size_t offset = 0;
  while (offset < text.size()) {
    char32_t letter = readLetter(text, offset);
    if (letter >= 0xFF01 && letter <= 0xFF5E) {
      letter -= 0xFEE0;
    }
    lowered.push_back(lowerLetter(letter));
  }
  std::string plain;
  for (char32_t letter : lowered) {
    writeLetter(plain, letter);
  }
  Letters letters = decomposeText(plain);
  compose(letters);
  std::string result;
  for (char32_t letter : letters) {
    writeLetter(result, lowerLetter(letter));
  }
  return result;
}

}

extern "C" {

Text mero_upper_text(const char *data, int64_t packed) {
  std::string_view text = viewPacked(data, packed);
  if (excessOf(packed) == 0 && isPlain(text)) {
    Text result = copyText(text);
    for (int64_t index = 0; index < result.length; index++) {
      char &letter = const_cast<char *>(result.data)[index];
      letter = static_cast<char>(letter - 32 * static_cast<int>(letter >= 'a' && letter <= 'z'));
    }
    return result;
  }
  std::string result;
  size_t offset = 0;
  while (offset < text.size()) {
    char32_t letter = readLetter(text, offset);
    const Expansion *expansion = nullptr;
    if (letter >= 0x80) {
      expansion = findEntry(upperExpansions, letter);
    }
    if (expansion == nullptr) {
      writeLetter(result, upperLetter(letter));
      continue;
    }
    for (char32_t part : expansion->parts) {
      if (part != 0) {
        writeLetter(result, part);
      }
    }
  }
  return createPacked(result);
}

Text mero_lower_text(const char *data, int64_t packed) {
  std::string_view text = viewPacked(data, packed);
  if (excessOf(packed) == 0 && isPlain(text)) {
    Text result = copyText(text);
    for (int64_t index = 0; index < result.length; index++) {
      char &letter = const_cast<char *>(result.data)[index];
      letter = static_cast<char>(letter + 32 * static_cast<int>(letter >= 'A' && letter <= 'Z'));
    }
    return result;
  }
  std::string result;
  size_t offset = 0;
  while (offset < text.size()) {
    size_t start = offset;
    char32_t letter = readLetter(text, offset);
    if (letter == 0x130) {
      writeLetter(result, 'i');
      writeLetter(result, 0x307);
    } else if (letter == 0x3A3 && endsWord(text, start, offset)) {
      writeLetter(result, 0x3C2);
    } else {
      writeLetter(result, lowerLetter(letter));
    }
  }
  return createPacked(result);
}

Text mero_normalize_letters(const char *data, int64_t packed, int32_t isComposed) {
  std::string_view text = viewPacked(data, packed);
  if (excessOf(packed) == 0) {
    return createPacked(text);
  }
  Letters letters = decomposeText(text);
  if (isComposed != 0) {
    compose(letters);
  }
  std::string result;
  for (char32_t letter : letters) {
    writeLetter(result, letter);
  }
  return createPacked(result);
}

double mero_compare_letters(const char *left, int64_t leftPacked, const char *right, int64_t rightPacked,
                            double strength, int32_t isNumeric) {
  std::string_view first = viewPacked(left, leftPacked);
  std::string_view second = viewPacked(right, rightPacked);
  if (first == second) {
    return 0;
  }
  SortKey firstKey = sortKey(first, isNumeric != 0);
  SortKey secondKey = sortKey(second, isNumeric != 0);
  int32_t order = compareValues(firstKey.primary, secondKey.primary);
  if (order == 0 && (strength == 1 || strength == 3)) {
    order = compareValues(firstKey.secondary, secondKey.secondary);
  }
  if (order == 0 && strength == 2) {
    order = compareValues(firstKey.letterCase, secondKey.letterCase);
  }
  if (order == 0 && strength == 3) {
    order = compareValues(firstKey.tertiary, secondKey.tertiary);
  }
  return order;
}

}
