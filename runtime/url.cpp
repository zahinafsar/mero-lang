#include "system.hpp"
#include "text.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <vector>

using namespace mero;

namespace {

enum Mark { SchemeEnd, UserStart, UserEnd, PassStart, PassEnd, HostStart, HostEnd, PortStart, PortEnd, PathStart, PathEnd, QueryEnd, MarkCount };

struct Address {
  std::string scheme;
  std::string user;
  std::string password;
  std::optional<std::string> host;
  int port = -1;
  std::vector<std::string> path;
  std::string opaque;
  bool isOpaque = false;
  std::optional<std::string> query;
  std::optional<std::string> fragment;
};

thread_local std::string written;
thread_local std::array<int32_t, MarkCount> marks;

bool isLetter(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool isDigit(char c) {
  return c >= '0' && c <= '9';
}

int hexValue(char c) {
  if (isDigit(c)) {
    return c - '0';
  }
  char low = static_cast<char>(c | 0x20);
  if (low >= 'a' && low <= 'f') {
    return low - 'a' + 10;
  }
  return -1;
}

int defaultPort(std::string_view scheme) {
  if (scheme == "http" || scheme == "ws") {
    return 80;
  }
  if (scheme == "https" || scheme == "wss") {
    return 443;
  }
  if (scheme == "ftp") {
    return 21;
  }
  return -1;
}

bool isSpecial(std::string_view scheme) {
  return scheme == "file" || defaultPort(scheme) != -1;
}

constexpr std::string_view controlSet = "";
constexpr std::string_view fragmentSet = " \"<>`";
constexpr std::string_view querySet = " \"#<>";
constexpr std::string_view specialQuerySet = " \"#<>'";
constexpr std::string_view pathSet = " \"#<>?^`{}";
constexpr std::string_view userSet = " \"#<>?^`{}/:;=@[\\]|";

void addEscaped(std::string &output, unsigned char byte) {
  constexpr char digits[] = "0123456789ABCDEF";
  output += '%';
  output += digits[byte >> 4];
  output += digits[byte & 15];
}

std::string escapeWith(std::string_view text, std::string_view set) {
  std::string output;
  for (char c : text) {
    auto byte = static_cast<unsigned char>(c);
    if (byte < 0x20 || byte > 0x7E || set.find(c) != std::string_view::npos) {
      addEscaped(output, byte);
    } else {
      output += c;
    }
  }
  return output;
}

char lowered(char c) {
  if (c >= 'A' && c <= 'Z') {
    return static_cast<char>(c | 0x20);
  }
  return c;
}

std::string unescape(std::string_view text) {
  std::string output;
  for (size_t index = 0; index < text.size(); index++) {
    if (text[index] == '%' && index + 2 < text.size() && hexValue(text[index + 1]) >= 0 && hexValue(text[index + 2]) >= 0) {
      output += static_cast<char>(hexValue(text[index + 1]) * 16 + hexValue(text[index + 2]));
      index += 2;
    } else {
      output += text[index];
    }
  }
  return output;
}

std::vector<char32_t> lettersOf(std::string_view text, bool &isValid) {
  std::vector<char32_t> letters;
  size_t index = 0;
  while (index < text.size()) {
    auto lead = static_cast<unsigned char>(text[index]);
    size_t size = 1;
    char32_t letter = lead;
    char32_t least = 0;
    if (lead >= 0xF0 && lead < 0xF5) {
      size = 4;
      letter = lead & 7;
      least = 0x10000;
    } else if (lead >= 0xE0 && lead < 0xF0) {
      size = 3;
      letter = lead & 15;
      least = 0x800;
    } else if (lead >= 0xC2 && lead < 0xE0) {
      size = 2;
      letter = lead & 31;
      least = 0x80;
    } else if (lead >= 0x80) {
      isValid = false;
      letters.push_back(0xFFFD);
      index++;
      continue;
    }
    size_t taken = 1;
    while (taken < size && index + taken < text.size() && (static_cast<unsigned char>(text[index + taken]) & 0xC0) == 0x80) {
      auto next = static_cast<unsigned char>(text[index + taken]);
      if (taken == 1 && ((lead == 0xE0 && next < 0xA0) || (lead == 0xED && next > 0x9F) || (lead == 0xF0 && next < 0x90) ||
                         (lead == 0xF4 && next > 0x8F))) {
        break;
      }
      letter = letter << 6 | (next & 0x3F);
      taken++;
    }
    index += taken;
    if (taken != size || letter < least) {
      isValid = false;
      letter = 0xFFFD;
    }
    letters.push_back(letter);
  }
  return letters;
}

void addLetter(std::string &output, char32_t letter) {
  if (letter < 0x80) {
    output += static_cast<char>(letter);
  } else if (letter < 0x800) {
    output += static_cast<char>(0xC0 | letter >> 6);
    output += static_cast<char>(0x80 | (letter & 0x3F));
  } else if (letter < 0x10000) {
    output += static_cast<char>(0xE0 | letter >> 12);
    output += static_cast<char>(0x80 | (letter >> 6 & 0x3F));
    output += static_cast<char>(0x80 | (letter & 0x3F));
  } else {
    output += static_cast<char>(0xF0 | letter >> 18);
    output += static_cast<char>(0x80 | (letter >> 12 & 0x3F));
    output += static_cast<char>(0x80 | (letter >> 6 & 0x3F));
    output += static_cast<char>(0x80 | (letter & 0x3F));
  }
}

std::string repairText(std::string_view text) {
  bool isValid = true;
  std::vector<char32_t> letters = lettersOf(text, isValid);
  if (isValid) {
    return std::string(text);
  }
  std::string output;
  for (char32_t letter : letters) {
    addLetter(output, letter);
  }
  return output;
}

char codeDigit(uint32_t digit) {
  if (digit < 26) {
    return static_cast<char>('a' + digit);
  }
  return static_cast<char>('0' + digit - 26);
}

std::string toPunycode(const std::vector<char32_t> &letters) {
  std::string output;
  for (char32_t letter : letters) {
    if (letter < 0x80) {
      output += static_cast<char>(letter);
    }
  }
  uint32_t basic = static_cast<uint32_t>(output.size());
  uint32_t handled = basic;
  if (basic > 0) {
    output += '-';
  }
  uint32_t current = 128;
  uint32_t delta = 0;
  uint32_t bias = 72;
  while (handled < letters.size()) {
    uint32_t least = UINT32_MAX;
    for (char32_t letter : letters) {
      if (letter >= current && letter < least) {
        least = letter;
      }
    }
    delta += (least - current) * (handled + 1);
    current = least;
    for (char32_t letter : letters) {
      if (letter < current) {
        delta++;
      }
      if (letter != current) {
        continue;
      }
      uint32_t rest = delta;
      for (uint32_t step = 36;; step += 36) {
        uint32_t limit = std::clamp<int32_t>(static_cast<int32_t>(step) - static_cast<int32_t>(bias), 1, 26);
        if (rest < limit) {
          break;
        }
        uint32_t digit = limit + (rest - limit) % (36 - limit);
        output += codeDigit(digit);
        rest = (rest - limit) / (36 - limit);
      }
      output += codeDigit(rest);
      uint32_t scaled = delta / 2;
      if (handled == basic) {
        scaled = delta / 700;
      }
      scaled += scaled / (handled + 1);
      uint32_t steps = 0;
      while (scaled > 455) {
        scaled /= 35;
        steps += 36;
      }
      bias = steps + 36 * scaled / (scaled + 38);
      delta = 0;
      handled++;
    }
    delta++;
    current++;
  }
  return output;
}

bool isPunycode(std::string_view text) {
  std::vector<char32_t> letters;
  size_t dash = text.rfind('-');
  if (dash != std::string_view::npos) {
    letters.assign(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(dash));
    text.remove_prefix(dash + 1);
  }
  if (text.empty()) {
    return false;
  }
  uint64_t current = 128;
  uint64_t place = 0;
  uint64_t bias = 72;
  size_t index = 0;
  while (index < text.size()) {
    uint64_t previous = place;
    uint64_t weight = 1;
    for (uint64_t step = 36;; step += 36) {
      if (index == text.size()) {
        return false;
      }
      char c = text[index];
      index++;
      uint64_t digit = 0;
      if (isDigit(c)) {
        digit = static_cast<uint64_t>(c - '0' + 26);
      } else if (isLetter(c)) {
        digit = static_cast<uint64_t>(lowered(c) - 'a');
      } else {
        return false;
      }
      place += digit * weight;
      uint64_t limit = 1;
      if (step >= bias + 26) {
        limit = 26;
      } else if (step > bias) {
        limit = step - bias;
      }
      if (digit < limit) {
        break;
      }
      weight *= 36 - limit;
      if (place > UINT32_MAX || weight > UINT32_MAX) {
        return false;
      }
    }
    uint64_t count = letters.size() + 1;
    uint64_t scaled = (place - previous) / 2;
    if (previous == 0) {
      scaled = place / 700;
    }
    scaled += scaled / count;
    uint64_t steps = 0;
    while (scaled > 455) {
      scaled /= 35;
      steps += 36;
    }
    bias = steps + 36 * scaled / (scaled + 38);
    current += place / count;
    place %= count;
    if (current < 0xA0 || current > 0x10FFFF || (current >= 0xD800 && current < 0xE000)) {
      return false;
    }
    letters.insert(letters.begin() + static_cast<std::ptrdiff_t>(place), static_cast<char32_t>(current));
    place++;
  }
  std::string decoded;
  for (char32_t letter : letters) {
    addLetter(decoded, letter);
  }
  return foldName(decoded) == decoded;
}

bool hasValidLabels(std::string_view domain) {
  size_t start = 0;
  while (start < domain.size()) {
    size_t end = std::min(domain.find('.', start), domain.size());
    std::string_view label = domain.substr(start, end - start);
    if (label.starts_with("xn--") && !isPunycode(label.substr(4))) {
      return false;
    }
    start = end + 1;
  }
  return true;
}

std::optional<std::string> asciiDomain(std::string_view domain) {
  bool isPlain = std::all_of(domain.begin(), domain.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; });
  std::string folded;
  if (isPlain) {
    for (char c : domain) {
      folded += lowered(c);
    }
    return folded;
  }
  bool isValid = true;
  std::vector<char32_t> given = lettersOf(domain, isValid);
  if (!isValid) {
    return std::nullopt;
  }
  std::string cleaned;
  for (char32_t letter : given) {
    if (letter == 0x3002 || letter == 0xFF0E || letter == 0xFF61) {
      cleaned += '.';
    } else if (letter == 0xDF) {
      addLetter(cleaned, letter);
    } else if (letter != 0xAD && letter != 0x200B && letter != 0x2060 && letter != 0xFEFF && !(letter >= 0xFE00 && letter <= 0xFE0F)) {
      addLetter(cleaned, letter);
    }
  }
  folded = foldName(cleaned);
  std::string output;
  size_t start = 0;
  while (start <= folded.size()) {
    size_t end = std::min(folded.find('.', start), folded.size());
    std::string_view label = std::string_view(folded).substr(start, end - start);
    std::vector<char32_t> letters = lettersOf(label, isValid);
    if (std::any_of(letters.begin(), letters.end(), [](char32_t letter) { return letter >= 0x80; })) {
      output += "xn--" + toPunycode(letters);
    } else {
      output += label;
    }
    if (end == folded.size()) {
      break;
    }
    output += '.';
    start = end + 1;
  }
  return output;
}

std::optional<uint64_t> readPart(std::string_view part) {
  if (part.empty()) {
    return std::nullopt;
  }
  uint64_t base = 10;
  if (part.size() >= 2 && part[0] == '0' && (part[1] == 'x' || part[1] == 'X')) {
    base = 16;
    part.remove_prefix(2);
  } else if (part.size() >= 2 && part[0] == '0') {
    base = 8;
    part.remove_prefix(1);
  }
  uint64_t value = 0;
  for (char c : part) {
    int digit = hexValue(c);
    if (digit < 0 || static_cast<uint64_t>(digit) >= base) {
      return std::nullopt;
    }
    value = std::min<uint64_t>(value * base + static_cast<uint64_t>(digit), uint64_t(1) << 40);
  }
  return value;
}

bool endsInNumber(std::string_view host) {
  if (!host.empty() && host.back() == '.') {
    host.remove_suffix(1);
  }
  size_t dot = host.rfind('.');
  std::string_view last = host;
  if (dot != std::string_view::npos) {
    last = host.substr(dot + 1);
  }
  if (last.empty()) {
    return false;
  }
  return std::all_of(last.begin(), last.end(), isDigit) || readPart(last).has_value();
}

std::optional<std::string> readFour(std::string_view host) {
  if (!host.empty() && host.back() == '.') {
    host.remove_suffix(1);
  }
  std::vector<uint64_t> numbers;
  size_t start = 0;
  while (true) {
    size_t end = std::min(host.find('.', start), host.size());
    std::optional<uint64_t> value = readPart(host.substr(start, end - start));
    if (!value || numbers.size() == 4) {
      return std::nullopt;
    }
    numbers.push_back(*value);
    if (end == host.size()) {
      break;
    }
    start = end + 1;
  }
  for (size_t index = 0; index + 1 < numbers.size(); index++) {
    if (numbers[index] > 255) {
      return std::nullopt;
    }
  }
  if (numbers.back() >= uint64_t(1) << (8 * (5 - numbers.size()))) {
    return std::nullopt;
  }
  uint64_t address = numbers.back();
  for (size_t index = 0; index + 1 < numbers.size(); index++) {
    address += numbers[index] << (8 * (3 - index));
  }
  std::string output;
  for (int shift = 24; shift >= 0; shift -= 8) {
    output += std::to_string(address >> shift & 255);
    if (shift > 0) {
      output += '.';
    }
  }
  return output;
}

std::optional<std::string> readSix(std::string_view text) {
  std::array<uint16_t, 8> pieces{};
  size_t piece = 0;
  int compress = -1;
  size_t index = 0;
  if (text.starts_with(":")) {
    if (!text.starts_with("::")) {
      return std::nullopt;
    }
    index = 2;
    piece = 1;
    compress = 1;
  }
  while (index < text.size()) {
    if (piece == 8) {
      return std::nullopt;
    }
    if (text[index] == ':') {
      if (compress != -1) {
        return std::nullopt;
      }
      index++;
      piece++;
      compress = static_cast<int>(piece);
      continue;
    }
    uint32_t value = 0;
    size_t length = 0;
    while (length < 4 && index < text.size() && hexValue(text[index]) >= 0) {
      value = value * 16 + static_cast<uint32_t>(hexValue(text[index]));
      index++;
      length++;
    }
    if (index < text.size() && text[index] == '.') {
      if (length == 0 || piece > 6) {
        return std::nullopt;
      }
      index -= length;
      int seen = 0;
      while (index < text.size()) {
        int number = -1;
        if (seen > 0) {
          if (text[index] != '.' || seen >= 4) {
            return std::nullopt;
          }
          index++;
        }
        if (index >= text.size() || !isDigit(text[index])) {
          return std::nullopt;
        }
        while (index < text.size() && isDigit(text[index])) {
          int digit = text[index] - '0';
          if (number == -1) {
            number = digit;
          } else if (number == 0) {
            return std::nullopt;
          } else {
            number = number * 10 + digit;
          }
          if (number > 255) {
            return std::nullopt;
          }
          index++;
        }
        pieces[piece] = static_cast<uint16_t>(pieces[piece] * 256 + number);
        seen++;
        if (seen == 2 || seen == 4) {
          piece++;
        }
      }
      if (seen != 4) {
        return std::nullopt;
      }
      break;
    }
    if (index < text.size()) {
      if (text[index] != ':' || index + 1 == text.size()) {
        return std::nullopt;
      }
      index++;
    }
    pieces[piece] = static_cast<uint16_t>(value);
    piece++;
  }
  if (compress != -1) {
    size_t swaps = piece - static_cast<size_t>(compress);
    piece = 7;
    while (piece != 0 && swaps > 0) {
      std::swap(pieces[piece], pieces[static_cast<size_t>(compress) + swaps - 1]);
      piece--;
      swaps--;
    }
  } else if (piece != 8) {
    return std::nullopt;
  }
  size_t bestStart = 8;
  size_t bestLength = 1;
  for (size_t start = 0; start < 8; start++) {
    size_t end = start;
    while (end < 8 && pieces[end] == 0) {
      end++;
    }
    if (end - start > bestLength) {
      bestStart = start;
      bestLength = end - start;
    }
  }
  std::string output = "[";
  for (size_t at = 0; at < 8; at++) {
    if (at == bestStart) {
      output += ':';
      if (at == 0) {
        output += ':';
      }
      at += bestLength - 1;
      continue;
    }
    char digits[8];
    snprintf(digits, sizeof(digits), "%x", pieces[at]);
    output += digits;
    if (at != 7) {
      output += ':';
    }
  }
  return output + "]";
}

std::optional<std::string> readHost(std::string_view text, bool special) {
  if (text.starts_with("[")) {
    if (!text.ends_with("]")) {
      return std::nullopt;
    }
    return readSix(text.substr(1, text.size() - 2));
  }
  constexpr std::string_view refused = " #/:<>?@[\\]^|";
  if (!special) {
    for (char c : text) {
      if (c == 0 || c == '\t' || c == '\n' || c == '\r' || refused.find(c) != std::string_view::npos) {
        return std::nullopt;
      }
    }
    return escapeWith(text, controlSet);
  }
  std::optional<std::string> domain = asciiDomain(unescape(text));
  if (!domain || domain->empty() || !hasValidLabels(*domain)) {
    return std::nullopt;
  }
  for (char c : *domain) {
    auto byte = static_cast<unsigned char>(c);
    if (byte <= 0x20 || byte >= 0x7F || c == '%' || refused.find(c) != std::string_view::npos) {
      return std::nullopt;
    }
  }
  if (endsInNumber(*domain)) {
    return readFour(*domain);
  }
  return domain;
}

bool isDriveLetter(std::string_view text) {
  return text.size() == 2 && isLetter(text[0]) && (text[1] == ':' || text[1] == '|');
}

bool startsWithDrive(std::string_view text) {
  return text.size() >= 2 && isDriveLetter(text.substr(0, 2)) &&
         (text.size() == 2 || std::string_view("/\\?#").find(text[2]) != std::string_view::npos);
}

void shorten(Address &address) {
  if (address.scheme == "file" && address.path.size() == 1 && address.path[0].size() == 2 && isLetter(address.path[0][0]) &&
      address.path[0][1] == ':') {
    return;
  }
  if (!address.path.empty()) {
    address.path.pop_back();
  }
}

int dotsIn(std::string_view segment) {
  int count = 0;
  while (!segment.empty()) {
    if (segment[0] == '.') {
      segment.remove_prefix(1);
    } else if (segment.size() >= 3 && segment[0] == '%' && segment[1] == '2' && (segment[2] | 0x20) == 'e') {
      segment.remove_prefix(3);
    } else {
      return 0;
    }
    count++;
  }
  return count;
}

void readPath(Address &address, std::string_view text) {
  bool special = isSpecial(address.scheme);
  auto isSlash = [&](char c) { return c == '/' || (special && c == '\\'); };
  size_t index = 0;
  while (true) {
    size_t end = index;
    while (end < text.size() && !isSlash(text[end])) {
      end++;
    }
    bool isLast = end == text.size();
    std::string segment = escapeWith(text.substr(index, end - index), pathSet);
    int dots = dotsIn(segment);
    if (dots == 2) {
      shorten(address);
      if (isLast) {
        address.path.emplace_back();
      }
    } else if (dots == 1) {
      if (isLast) {
        address.path.emplace_back();
      }
    } else {
      if (address.scheme == "file" && address.path.empty() && isDriveLetter(segment)) {
        segment[1] = ':';
      }
      address.path.push_back(segment);
    }
    if (isLast) {
      return;
    }
    index = end + 1;
  }
}

void startPath(Address &address, std::string_view text) {
  bool special = isSpecial(address.scheme);
  if (text.empty() && !special) {
    return;
  }
  if (!text.empty() && (text[0] == '/' || (special && text[0] == '\\'))) {
    text.remove_prefix(1);
  }
  readPath(address, text);
}

bool readPort(Address &address, std::string_view text) {
  int value = 0;
  for (char c : text) {
    if (!isDigit(c)) {
      return false;
    }
    value = value * 10 + (c - '0');
    if (value > 65535) {
      return false;
    }
  }
  address.port = -1;
  if (!text.empty() && value != defaultPort(address.scheme)) {
    address.port = value;
  }
  return true;
}

bool readAuthority(Address &address, std::string_view text) {
  bool special = isSpecial(address.scheme);
  size_t at = text.rfind('@');
  bool hasUser = at != std::string_view::npos;
  if (hasUser) {
    std::string_view given = text.substr(0, at);
    size_t colon = given.find(':');
    address.user = escapeWith(given.substr(0, colon), userSet);
    if (colon != std::string_view::npos) {
      address.password = escapeWith(given.substr(colon + 1), userSet);
    }
    text.remove_prefix(at + 1);
  }
  size_t colon = std::string_view::npos;
  bool isInside = false;
  for (size_t index = 0; index < text.size(); index++) {
    if (text[index] == '[') {
      isInside = true;
    } else if (text[index] == ']') {
      isInside = false;
    } else if (text[index] == ':' && !isInside) {
      colon = index;
      break;
    }
  }
  std::string_view host = text.substr(0, colon);
  if (host.empty()) {
    if (special || hasUser || colon != std::string_view::npos) {
      return false;
    }
    address.host = "";
    return true;
  }
  address.host = readHost(host, special);
  if (!address.host) {
    return false;
  }
  return colon == std::string_view::npos || readPort(address, text.substr(colon + 1));
}

std::string cleanInput(std::string_view text, bool trims) {
  while (trims && !text.empty() && static_cast<unsigned char>(text.front()) <= 0x20) {
    text.remove_prefix(1);
  }
  while (trims && !text.empty() && static_cast<unsigned char>(text.back()) <= 0x20) {
    text.remove_suffix(1);
  }
  std::string output;
  for (char c : text) {
    if (c != '\t' && c != '\n' && c != '\r') {
      output += c;
    }
  }
  return repairText(output);
}

void setQuery(Address &address, std::string_view text) {
  if (isSpecial(address.scheme)) {
    address.query = escapeWith(text, specialQuerySet);
  } else {
    address.query = escapeWith(text, querySet);
  }
}

std::optional<Address> readAddress(std::string_view given, const Address *base) {
  std::string cleaned = cleanInput(given, true);
  std::string_view text = cleaned;
  Address address;
  if (size_t hash = text.find('#'); hash != std::string_view::npos) {
    address.fragment = escapeWith(text.substr(hash + 1), fragmentSet);
    text = text.substr(0, hash);
  }
  size_t end = 0;
  while (end < text.size() && (isLetter(text[end]) || (end > 0 && (isDigit(text[end]) || text[end] == '+' || text[end] == '-' ||
                                                                   text[end] == '.')))) {
    end++;
  }
  bool hasScheme = end > 0 && end < text.size() && text[end] == ':';
  if (hasScheme) {
    for (char c : text.substr(0, end)) {
      address.scheme += lowered(c);
    }
    text.remove_prefix(end + 1);
  } else if (base == nullptr) {
    return std::nullopt;
  } else if (base->isOpaque) {
    if (!text.empty() || !address.fragment) {
      return std::nullopt;
    }
    Address result = *base;
    result.fragment = address.fragment;
    return result;
  } else {
    address.scheme = base->scheme;
  }
  bool special = isSpecial(address.scheme);
  auto isSlash = [&](char c) { return c == '/' || (special && c == '\\'); };
  bool isRelative = !hasScheme;
  if (hasScheme && special && base != nullptr && base->scheme == address.scheme && address.scheme != "file" &&
      !text.starts_with("//")) {
    isRelative = true;
  }
  size_t question = text.find('?');
  std::string_view head = text.substr(0, question);
  auto takeQuery = [&]() {
    if (question != std::string_view::npos) {
      setQuery(address, text.substr(question + 1));
    }
  };
  if (address.scheme == "file") {
    address.host = "";
    bool hasBase = base != nullptr && base->scheme == "file";
    size_t slashes = 0;
    while (slashes < 2 && slashes < head.size() && isSlash(head[slashes])) {
      slashes++;
    }
    if (slashes == 2) {
      head.remove_prefix(2);
      size_t stop = 0;
      while (stop < head.size() && !isSlash(head[stop])) {
        stop++;
      }
      std::string_view host = head.substr(0, stop);
      if (isDriveLetter(host)) {
        readPath(address, head);
      } else {
        if (!host.empty()) {
          address.host = readHost(host, true);
          if (!address.host) {
            return std::nullopt;
          }
          if (*address.host == "localhost") {
            address.host = "";
          }
        }
        startPath(address, head.substr(stop));
      }
      takeQuery();
      return address;
    }
    if (slashes == 1) {
      if (hasBase) {
        address.host = base->host;
        if (!startsWithDrive(head.substr(1)) && !base->path.empty() && base->path[0].size() == 2 && isLetter(base->path[0][0]) &&
            base->path[0][1] == ':') {
          address.path.push_back(base->path[0]);
        }
      }
      readPath(address, head.substr(1));
      takeQuery();
      return address;
    }
    if (!hasBase) {
      readPath(address, head);
      takeQuery();
      return address;
    }
    isRelative = true;
  }
  if (isRelative) {
    size_t slashes = 0;
    while (slashes < 2 && slashes < head.size() && isSlash(head[slashes])) {
      slashes++;
    }
    if (slashes < 2) {
      address.host = base->host;
      address.user = base->user;
      address.password = base->password;
      address.port = base->port;
      if (slashes == 1) {
        readPath(address, head.substr(1));
        takeQuery();
        return address;
      }
      address.path = base->path;
      if (head.empty()) {
        address.query = base->query;
        takeQuery();
        return address;
      }
      if (address.scheme == "file" && startsWithDrive(head)) {
        address.path.clear();
      } else {
        shorten(address);
      }
      readPath(address, head);
      takeQuery();
      return address;
    }
  }
  if (special) {
    while (!head.empty() && isSlash(head[0])) {
      head.remove_prefix(1);
    }
  } else if (head.starts_with("//")) {
    head.remove_prefix(2);
  } else if (head.starts_with("/")) {
    readPath(address, head.substr(1));
    takeQuery();
    return address;
  } else {
    address.isOpaque = true;
    std::string_view body = head;
    size_t spaces = 0;
    while (spaces < body.size() && body[body.size() - 1 - spaces] == ' ') {
      spaces++;
    }
    address.opaque = escapeWith(body, controlSet);
    if (spaces > 0 && (question != std::string_view::npos || address.fragment)) {
      address.opaque.pop_back();
      address.opaque += "%20";
    }
    takeQuery();
    return address;
  }
  size_t stop = 0;
  while (stop < head.size() && !isSlash(head[stop])) {
    stop++;
  }
  if (!readAuthority(address, head.substr(0, stop))) {
    return std::nullopt;
  }
  startPath(address, head.substr(stop));
  takeQuery();
  return address;
}

void writeAddress(const Address &address) {
  written = address.scheme + ":";
  auto mark = [](Mark name) { marks[name] = static_cast<int32_t>(written.size()); };
  mark(SchemeEnd);
  if (address.host) {
    written += "//";
  }
  mark(UserStart);
  written += address.user;
  mark(UserEnd);
  if (!address.password.empty()) {
    written += ":";
  }
  mark(PassStart);
  written += address.password;
  mark(PassEnd);
  if (!address.user.empty() || !address.password.empty()) {
    written += "@";
  }
  mark(HostStart);
  written += address.host.value_or("");
  mark(HostEnd);
  if (address.port != -1) {
    written += ":";
  }
  mark(PortStart);
  if (address.port != -1) {
    written += std::to_string(address.port);
  }
  mark(PortEnd);
  if (!address.host && !address.isOpaque && address.path.size() > 1 && address.path[0].empty()) {
    written += "/.";
  }
  mark(PathStart);
  if (address.isOpaque) {
    written += address.opaque;
  } else {
    for (const std::string &segment : address.path) {
      written += "/" + segment;
    }
  }
  mark(PathEnd);
  if (address.query) {
    written += "?" + *address.query;
  }
  mark(QueryEnd);
  if (address.fragment) {
    written += "#" + *address.fragment;
  }
}

bool changeAddress(Address &address, std::string_view part, std::string_view value) {
  bool cannotHave = !address.host || address.host->empty() || address.scheme == "file";
  bool special = isSpecial(address.scheme);
  if (part == "protocol") {
    size_t end = 0;
    std::string scheme;
    while (end < value.size() && value[end] != ':') {
      char c = value[end];
      if (!isLetter(c) && (end == 0 || (!isDigit(c) && c != '+' && c != '-' && c != '.'))) {
        return false;
      }
      scheme += lowered(c);
      end++;
    }
    bool hasParts = !address.user.empty() || !address.password.empty() || address.port != -1;
    if (scheme.empty() || isSpecial(scheme) != special || (scheme == "file" && hasParts) ||
        (address.scheme == "file" && (!address.host || address.host->empty()))) {
      return false;
    }
    address.scheme = scheme;
    if (address.port == defaultPort(scheme)) {
      address.port = -1;
    }
    return true;
  }
  if (part == "username" || part == "password") {
    if (cannotHave) {
      return false;
    }
    std::string escaped = escapeWith(repairText(value), userSet);
    if (part == "username") {
      address.user = escaped;
    } else {
      address.password = escaped;
    }
    return true;
  }
  if (part == "port") {
    if (cannotHave) {
      return false;
    }
    size_t end = 0;
    while (end < value.size() && isDigit(value[end])) {
      end++;
    }
    if (end == 0 && !value.empty()) {
      return false;
    }
    return readPort(address, value.substr(0, end));
  }
  if (part == "host" || part == "hostname") {
    if (address.isOpaque) {
      return false;
    }
    std::string cleaned = cleanInput(value, false);
    std::string_view text = cleaned;
    size_t stop = 0;
    while (stop < text.size() && text[stop] != '/' && text[stop] != '?' && text[stop] != '#' && !(special && text[stop] == '\\')) {
      stop++;
    }
    text = text.substr(0, stop);
    if (text.find('@') != std::string_view::npos) {
      return false;
    }
    size_t from = 0;
    if (text.starts_with("[")) {
      from = std::min(text.find(']'), text.size());
    }
    size_t colon = text.find(':', from);
    if (address.scheme == "file") {
      colon = std::string_view::npos;
    }
    std::string_view name = text.substr(0, colon);
    if (part == "hostname" && colon != std::string_view::npos) {
      return false;
    }
    if (name.empty()) {
      if (special && address.scheme != "file") {
        return false;
      }
      if (!address.user.empty() || !address.password.empty() || address.port != -1) {
        return false;
      }
      address.host = "";
      return true;
    }
    std::optional<std::string> host = readHost(name, special);
    if (!host) {
      return false;
    }
    address.host = host;
    if (address.scheme == "file" && *host == "localhost") {
      address.host = "";
    }
    if (colon != std::string_view::npos && address.scheme != "file") {
      std::string_view digits = text.substr(colon + 1);
      size_t end = 0;
      while (end < digits.size() && isDigit(digits[end])) {
        end++;
      }
      if (end > 0) {
        readPort(address, digits.substr(0, end));
      }
    }
    return true;
  }
  std::string cleaned = cleanInput(value, false);
  if (part == "pathname") {
    if (address.isOpaque) {
      return false;
    }
    address.path.clear();
    startPath(address, cleaned);
    if (cleaned.empty() && !special && !address.host) {
      address.path.emplace_back();
    }
    return true;
  }
  if (part == "search") {
    address.query.reset();
    if (cleaned.starts_with("?")) {
      setQuery(address, std::string_view(cleaned).substr(1));
    } else if (!cleaned.empty()) {
      setQuery(address, cleaned);
    }
    return true;
  }
  address.fragment.reset();
  if (cleaned.starts_with("#")) {
    address.fragment = escapeWith(std::string_view(cleaned).substr(1), fragmentSet);
  } else if (!cleaned.empty()) {
    address.fragment = escapeWith(cleaned, fragmentSet);
  }
  return true;
}

std::string_view viewOf(const char *data, int64_t length) {
  return {data, static_cast<size_t>(length)};
}

bool isKeptByUri(unsigned char byte, bool isComponent) {
  if (isLetter(static_cast<char>(byte)) || isDigit(static_cast<char>(byte))) {
    return true;
  }
  std::string_view kept = "-_.!~*'();/?:@&=+$,#";
  if (isComponent) {
    kept = "-_.!~*'()";
  }
  return byte != 0 && kept.find(static_cast<char>(byte)) != std::string_view::npos;
}

char32_t unitRank(char32_t letter) {
  if (letter >= 0xE000 && letter < 0x10000) {
    return letter + 0x200000;
  }
  return letter;
}

thread_local bool hasBadUri = false;

}

extern "C" {

int32_t mero_read_address(const char *text, int64_t length, const char *base, int64_t baseLength) {
  std::optional<Address> origin;
  if (baseLength > 0) {
    origin = readAddress(viewOf(base, baseLength), nullptr);
    if (!origin) {
      return 0;
    }
  }
  const Address *known = nullptr;
  if (origin) {
    known = &*origin;
  }
  std::optional<Address> address = readAddress(viewOf(text, length), known);
  if (!address) {
    return 0;
  }
  writeAddress(*address);
  return 1;
}

int32_t mero_change_address(const char *text, int64_t length, const char *part, int64_t partLength, const char *value,
                            int64_t valueLength) {
  std::optional<Address> address = readAddress(viewOf(text, length), nullptr);
  if (!address || !changeAddress(*address, viewOf(part, partLength), viewOf(value, valueLength))) {
    return 0;
  }
  writeAddress(*address);
  return 1;
}

Text mero_written_address() {
  return copyText(written);
}

double mero_address_mark(int32_t index) {
  return marks[static_cast<size_t>(index)];
}

Text mero_encode_uri(const char *data, int64_t length, int32_t isComponent) {
  std::string output;
  for (char c : viewOf(data, length)) {
    auto byte = static_cast<unsigned char>(c);
    if (isKeptByUri(byte, isComponent != 0)) {
      output += c;
    } else {
      addEscaped(output, byte);
    }
  }
  return copyText(output);
}

Text mero_decode_uri(const char *data, int64_t length, int32_t isComponent) {
  std::string_view text = viewOf(data, length);
  std::string output;
  hasBadUri = false;
  for (size_t index = 0; index < text.size();) {
    if (text[index] != '%') {
      output += text[index];
      index++;
      continue;
    }
    std::string letter;
    size_t start = index;
    size_t size = 1;
    for (size_t taken = 0; taken < size; taken++) {
      if (index + 2 >= text.size() || text[index] != '%' || hexValue(text[index + 1]) < 0 || hexValue(text[index + 2]) < 0) {
        hasBadUri = true;
        return copyText("");
      }
      auto byte = static_cast<unsigned char>(hexValue(text[index + 1]) * 16 + hexValue(text[index + 2]));
      letter += static_cast<char>(byte);
      index += 3;
      if (taken == 0 && byte >= 0xF0) {
        size = 4;
      } else if (taken == 0 && byte >= 0xE0) {
        size = 3;
      } else if (taken == 0 && byte >= 0xC0) {
        size = 2;
      }
    }
    bool isValid = true;
    lettersOf(letter, isValid);
    if (!isValid) {
      hasBadUri = true;
      return copyText("");
    }
    if (isComponent == 0 && size == 1 && std::string_view(";/?:@&=+$,#").find(letter[0]) != std::string_view::npos && letter[0] != 0) {
      output += text.substr(start, 3);
    } else {
      output += letter;
    }
  }
  return copyText(output);
}

int32_t mero_has_bad_uri() {
  return hasBadUri;
}

Text mero_encode_form(const char *data, int64_t length) {
  std::string output;
  for (char c : viewOf(data, length)) {
    auto byte = static_cast<unsigned char>(c);
    if (isLetter(c) || isDigit(c) || c == '*' || c == '-' || c == '.' || c == '_') {
      output += c;
    } else if (c == ' ') {
      output += '+';
    } else {
      addEscaped(output, byte);
    }
  }
  return copyText(output);
}

Text mero_decode_form(const char *data, int64_t length) {
  std::string spaced(viewOf(data, length));
  std::replace(spaced.begin(), spaced.end(), '+', ' ');
  return copyText(repairText(unescape(spaced)));
}

int32_t mero_compare_units(const char *left, int64_t leftLength, const char *right, int64_t rightLength) {
  bool isValid = true;
  std::vector<char32_t> first = lettersOf(viewOf(left, leftLength), isValid);
  std::vector<char32_t> second = lettersOf(viewOf(right, rightLength), isValid);
  for (size_t index = 0; index < std::min(first.size(), second.size()); index++) {
    char32_t one = unitRank(first[index]);
    char32_t two = unitRank(second[index]);
    if (one < two) {
      return -1;
    }
    if (one > two) {
      return 1;
    }
  }
  if (first.size() < second.size()) {
    return -1;
  }
  return first.size() > second.size();
}

Text mero_encode_binary(const char *data, int64_t length) {
  hasBadUri = false;
  bool isValid = true;
  std::string bytes;
  for (char32_t letter : lettersOf(viewOf(data, length), isValid)) {
    if (letter > 255) {
      hasBadUri = true;
      return copyText("");
    }
    bytes += static_cast<char>(letter);
  }
  size_t padding = (3 - bytes.size() % 3) % 3;
  constexpr char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string output;
  for (size_t index = 0; index < bytes.size(); index += 3) {
    auto at = [&](size_t offset) {
      if (index + offset >= bytes.size()) {
        return uint32_t(0);
      }
      return static_cast<uint32_t>(static_cast<unsigned char>(bytes[index + offset]));
    };
    uint32_t group = at(0) << 16 | at(1) << 8 | at(2);
    output += digits[group >> 18];
    output += digits[group >> 12 & 63];
    output += digits[group >> 6 & 63];
    output += digits[group & 63];
  }
  output.replace(output.size() - padding, padding, padding, '=');
  return copyText(output);
}

Text mero_decode_binary(const char *data, int64_t length) {
  hasBadUri = false;
  std::string cleaned;
  for (char c : viewOf(data, length)) {
    if (c != ' ' && c != '\t' && c != '\n' && c != '\f' && c != '\r') {
      cleaned += c;
    }
  }
  if (cleaned.size() % 4 == 0 && cleaned.ends_with("==")) {
    cleaned.resize(cleaned.size() - 2);
  } else if (cleaned.size() % 4 == 0 && cleaned.ends_with("=")) {
    cleaned.pop_back();
  }
  std::string output;
  uint32_t group = 0;
  int bits = 0;
  hasBadUri = cleaned.size() % 4 == 1;
  for (char c : cleaned) {
    uint32_t value = 64;
    if (c >= 'A' && c <= 'Z') {
      value = static_cast<uint32_t>(c - 'A');
    } else if (c >= 'a' && c <= 'z') {
      value = static_cast<uint32_t>(c - 'a' + 26);
    } else if (isDigit(c)) {
      value = static_cast<uint32_t>(c - '0' + 52);
    } else if (c == '+') {
      value = 62;
    } else if (c == '/') {
      value = 63;
    }
    if (value == 64) {
      hasBadUri = true;
      break;
    }
    group = group << 6 | value;
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      addLetter(output, group >> bits & 255);
    }
  }
  if (hasBadUri) {
    output.clear();
  }
  return copyText(output);
}

Text mero_decode_bytes(const uint8_t *data, int64_t length, int32_t encoding, int32_t isFatal, int32_t keepsMark) {
  hasBadUri = false;
  std::string output;
  bool isValid = true;
  std::vector<char32_t> letters;
  if (encoding == 0) {
    letters = lettersOf({reinterpret_cast<const char *>(data), static_cast<size_t>(length)}, isValid);
  } else {
    for (int64_t index = 0; index < length; index += 2) {
      if (index + 1 >= length) {
        letters.push_back(0xFFFD);
        isValid = false;
        break;
      }
      auto unitAt = [&](int64_t at) {
        if (encoding == 1) {
          return data[at] | data[at + 1] << 8;
        }
        return data[at] << 8 | data[at + 1];
      };
      int unit = unitAt(index);
      if (unit >= 0xD800 && unit < 0xDC00 && index + 3 < length) {
        int next = unitAt(index + 2);
        if (next >= 0xDC00 && next < 0xE000) {
          letters.push_back(static_cast<char32_t>(0x10000 + ((unit - 0xD800) << 10) + (next - 0xDC00)));
          index += 2;
          continue;
        }
      }
      if (unit >= 0xD800 && unit < 0xE000) {
        unit = 0xFFFD;
        isValid = false;
      }
      letters.push_back(static_cast<char32_t>(unit));
    }
  }
  hasBadUri = !isValid && isFatal != 0;
  size_t start = 0;
  if (keepsMark == 0 && !letters.empty() && letters[0] == 0xFEFF) {
    start = 1;
  }
  for (size_t index = start; index < letters.size() && !hasBadUri; index++) {
    addLetter(output, letters[index]);
  }
  return copyText(output);
}

}
