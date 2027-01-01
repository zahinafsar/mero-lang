#include "memory.hpp"
#include "text.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <string_view>

using namespace mero;

namespace {

bool isWide(int32_t point) {
  return (point >= 0x1100 && point <= 0x115F) || (point >= 0x2E80 && point <= 0x303E) ||
         (point >= 0x3041 && point <= 0xA4CF) || (point >= 0xAC00 && point <= 0xD7A3) ||
         (point >= 0xF900 && point <= 0xFAFF) || (point >= 0xFE30 && point <= 0xFE6F) ||
         (point >= 0xFF00 && point <= 0xFF60) || (point >= 0xFFE0 && point <= 0xFFE6) ||
         (point >= 0x1F300 && point <= 0x1F64F) || (point >= 0x1F900 && point <= 0x1F9FF) ||
         (point >= 0x20000 && point <= 0x3FFFD);
}

bool isHidden(int32_t point) {
  return point <= 0x1F || (point >= 0x7F && point <= 0x9F) || (point >= 0x300 && point <= 0x36F) ||
         (point >= 0x200B && point <= 0x200F) || (point >= 0x20D0 && point <= 0x20FF) ||
         (point >= 0xFE00 && point <= 0xFE0F) || (point >= 0xFE20 && point <= 0xFE2F);
}

void appendQuoted(std::string &result, std::string_view text) {
  static const char *digits = "0123456789ABCDEF";
  char quote = '\'';
  if (text.find('\'') != std::string_view::npos) {
    if (text.find('"') == std::string_view::npos) {
      quote = '"';
    } else if (text.find('`') == std::string_view::npos && text.find("${") == std::string_view::npos) {
      quote = '`';
    }
  }
  result += quote;
  for (size_t index = 0; index < text.size(); index++) {
    auto code = static_cast<unsigned char>(text[index]);
    if (code == 0xC2 && index + 1 < text.size() && static_cast<unsigned char>(text[index + 1]) < 0xA0) {
      index++;
      code = static_cast<unsigned char>(text[index]);
    } else if (code >= 0x80) {
      result += text[index];
      continue;
    }
    if (code == '\n') {
      result += "\\n";
    } else if (code == '\t') {
      result += "\\t";
    } else if (code == '\r') {
      result += "\\r";
    } else if (code == '\b') {
      result += "\\b";
    } else if (code == '\f') {
      result += "\\f";
    } else if (code == '\\') {
      result += "\\\\";
    } else if (code == '\'' && quote == '\'') {
      result += "\\'";
    } else if (code < 0x20 || code >= 0x7F) {
      result += "\\x";
      result += digits[code / 16];
      result += digits[code % 16];
    } else {
      result += text[index];
    }
  }
  result += quote;
}

Text copyResult(const std::string &text) {
  if (text.empty()) {
    return {"", 0};
  }
  char *result = allocateText(static_cast<int64_t>(text.size()), librarySite());
  std::memcpy(result, text.data(), text.size());
  return {result, static_cast<int64_t>(text.size())};
}

}

extern "C" {

double mero_text_units(const char *data, int64_t length) {
  return static_cast<double>(countUnits(data, length));
}

double mero_text_width(const char *data, int64_t length) {
  double width = 0;
  int64_t index = 0;
  while (index < length) {
    auto lead = static_cast<unsigned char>(data[index]);
    int32_t point = lead;
    int64_t size = 1;
    if (lead >= 0xF0) {
      size = 4;
      point = lead & 7;
    } else if (lead >= 0xE0) {
      size = 3;
      point = lead & 15;
    } else if (lead >= 0xC0) {
      size = 2;
      point = lead & 31;
    }
    for (int64_t next = index + 1; next < index + size && next < length; next++) {
      point = (point << 6) | (static_cast<unsigned char>(data[next]) & 0x3F);
    }
    index += size;
    if (isWide(point)) {
      width += 2;
    } else if (!isHidden(point)) {
      width += 1;
    }
  }
  return width;
}

Text mero_quote_text(const char *data, int64_t length, double indent) {
  std::string_view text(data, static_cast<size_t>(length));
  std::string result;
  int64_t units = countUnits(data, length);
  if (units <= 16 || static_cast<double>(units) <= 80 - indent - 4) {
    appendQuoted(result, text);
    return copyResult(result);
  }
  while (!text.empty()) {
    size_t end = text.find('\n');
    if (end == std::string_view::npos) {
      end = text.size();
    } else {
      end++;
    }
    if (!result.empty()) {
      result += " +\n" + std::string(static_cast<size_t>(indent) + 2, ' ');
    }
    appendQuoted(result, text.substr(0, end));
    text.remove_prefix(end);
  }
  return copyResult(result);
}

double mero_grid_columns(double wide, double average, double count, double room) {
  double biased = std::max(wide - 3 - std::sqrt(wide - average), 1.0);
  double ideal = std::floor(std::sqrt(2.5 * biased * count) / biased + 0.5);
  return std::min({ideal, std::floor(room / wide), 12.0, 15.0});
}

Text mero_padding(double count) {
  return copyResult(std::string(static_cast<size_t>(std::max(count, 0.0)), ' '));
}

}
