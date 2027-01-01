#include "digits.hpp"

#include "system.hpp"
#include "text.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>

using namespace mero;

namespace {

constexpr int extraDigits = 20;
constexpr int mostDigits = 767;
constexpr const char *digitLetters = "0123456789abcdefghijklmnopqrstuvwxyz";

Digits exactDigits(double value, int count) {
  char buffer[mostDigits + 16];
  int size = std::snprintf(buffer, sizeof(buffer), "%.*e", std::clamp(count, 1, mostDigits) - 1, value);
  std::string_view text(buffer, static_cast<size_t>(size));
  size_t mark = text.find('e');
  Digits result;
  result.exponent = std::atoi(buffer + mark + 1);
  for (char letter : text.substr(0, mark)) {
    if (letter >= '0' && letter <= '9') {
      result.text += letter;
    }
  }
  return result;
}

bool needsExactTail(const std::string &digits, size_t count) {
  return digits.size() < mostDigits && digits[count] == '5' &&
         digits.find_first_not_of('0', count + 1) == std::string::npos;
}

std::string shortest(double value) {
  char buffer[40];
  return {buffer, std::to_chars(buffer, buffer + sizeof(buffer), value, std::chars_format::scientific).ptr};
}

std::string writeExponent(const std::string &digits, int exponent) {
  std::string result = digits.substr(0, 1);
  if (digits.size() > 1) {
    result += "." + digits.substr(1);
  }
  result += "e";
  if (exponent >= 0) {
    result += "+";
  }
  return result + std::to_string(exponent);
}

std::string signOf(double value) {
  if (value < 0) {
    return "-";
  }
  return "";
}

Text createText(const std::string &text) {
  return copyText(text);
}

std::string writeRadix(double value, int radix) {
  double whole = std::floor(value);
  double fraction = value - whole;
  double delta = 0.5 * (std::nextafter(value, std::numeric_limits<double>::infinity()) - value);
  delta = std::max(std::numeric_limits<double>::denorm_min(), delta);
  std::string tail;
  if (fraction >= delta) {
    do {
      fraction *= radix;
      delta *= radix;
      int digit = static_cast<int>(fraction);
      tail += digitLetters[digit];
      fraction -= digit;
      bool isUpper = fraction > 0.5 || (fraction == 0.5 && (digit & 1) != 0);
      if (isUpper && fraction + delta > 1) {
        while (true) {
          if (tail.empty()) {
            whole += 1;
            break;
          }
          char last = tail.back();
          tail.pop_back();
          int previous = static_cast<int>(std::string_view(digitLetters).find(last));
          if (previous + 1 < radix) {
            tail += digitLetters[previous + 1];
            break;
          }
        }
        break;
      }
    } while (fraction >= delta);
  }
  std::string head;
  while (whole >= 0x1p53 * radix) {
    whole /= radix;
    head += '0';
  }
  do {
    double rest = std::fmod(whole, radix);
    head += digitLetters[static_cast<int>(rest)];
    whole = (whole - rest) / radix;
  } while (whole > 0);
  std::reverse(head.begin(), head.end());
  if (!tail.empty()) {
    head += "." + tail;
  }
  return head;
}

}

namespace mero {

Digits roundDigits(double value, int count, bool isFixed) {
  if (value == 0) {
    if (isFixed) {
      count++;
    }
    return {std::string(static_cast<size_t>(std::max(count, 1)), '0'), 0};
  }
  int guess = count + extraDigits;
  if (isFixed) {
    guess += std::max(static_cast<int>(std::floor(std::log10(value))) + 2, 1);
  }
  Digits digits = exactDigits(value, guess);
  if (isFixed) {
    count += digits.exponent + 1;
  }
  if (count < 0) {
    return {"", 0};
  }
  auto size = static_cast<size_t>(count);
  if (size >= digits.text.size()) {
    digits.text.resize(size, '0');
    return digits;
  }
  if (needsExactTail(digits.text, size)) {
    digits = exactDigits(value, mostDigits);
  }
  bool isUp = digits.text[size] >= '5';
  digits.text.resize(size);
  if (!isUp) {
    return digits;
  }
  size_t index = size;
  while (index > 0 && digits.text[index - 1] == '9') {
    digits.text[index - 1] = '0';
    index--;
  }
  if (index > 0) {
    digits.text[index - 1]++;
    return digits;
  }
  digits.text.insert(digits.text.begin(), '1');
  digits.exponent++;
  if (!isFixed) {
    digits.text.pop_back();
  }
  return digits;
}

std::string writeFixed(double value, int places) {
  Digits digits = roundDigits(std::fabs(value), places, true);
  auto wanted = static_cast<size_t>(places) + 1;
  if (digits.text.size() < wanted) {
    digits.text.insert(0, wanted - digits.text.size(), '0');
  }
  if (places > 0) {
    digits.text.insert(digits.text.size() - static_cast<size_t>(places), ".");
  }
  return digits.text;
}

}

extern "C" {

Text mero_number_text(double value) {
  return createText(formatNumber(value));
}

Text mero_fixed_text(double value, double places) {
  if (!(std::fabs(value) < 1e21)) {
    return createText(formatNumber(value));
  }
  return createText(signOf(value) + writeFixed(value, static_cast<int>(places)));
}

Text mero_exponent_text(double value, double places) {
  if (!std::isfinite(value)) {
    return createText(formatNumber(value));
  }
  if (places < 0) {
    std::string text = shortest(std::fabs(value));
    size_t mark = text.find('e');
    std::string digits = text.substr(0, 1);
    if (mark > 2) {
      digits += text.substr(2, mark - 2);
    }
    return createText(signOf(value) + writeExponent(digits, std::atoi(text.c_str() + mark + 1)));
  }
  Digits digits = roundDigits(std::fabs(value), static_cast<int>(places) + 1, false);
  return createText(signOf(value) + writeExponent(digits.text, digits.exponent));
}

Text mero_precise_text(double value, double precision) {
  if (!std::isfinite(value)) {
    return createText(formatNumber(value));
  }
  int count = static_cast<int>(precision);
  Digits digits = roundDigits(std::fabs(value), count, false);
  if (digits.exponent < -6 || digits.exponent >= count) {
    return createText(signOf(value) + writeExponent(digits.text, digits.exponent));
  }
  if (digits.exponent < 0) {
    return createText(signOf(value) + "0." + std::string(static_cast<size_t>(-digits.exponent - 1), '0') + digits.text);
  }
  if (digits.exponent + 1 < count) {
    digits.text.insert(static_cast<size_t>(digits.exponent) + 1, ".");
  }
  return createText(signOf(value) + digits.text);
}

Text mero_radix_text(double value, double radix) {
  if (!std::isfinite(value) || radix == 10) {
    return createText(formatNumber(value));
  }
  return createText(signOf(value) + writeRadix(std::fabs(value), static_cast<int>(radix)));
}

double mero_parse_integer(const char *data, int64_t packed, double wantedRadix) {
  std::string_view text = trimStart({data, static_cast<size_t>(bytesOf(packed))});
  bool isNegative = text.starts_with('-');
  if (isNegative || text.starts_with('+')) {
    text.remove_prefix(1);
  }
  int radix = static_cast<int>(wantedRadix);
  if (radix != 0 && (radix < 2 || radix > 36)) {
    return std::nan("");
  }
  if ((radix == 0 || radix == 16) && (text.starts_with("0x") || text.starts_with("0X"))) {
    text.remove_prefix(2);
    radix = 16;
  }
  if (radix == 0) {
    radix = 10;
  }
  size_t count = 0;
  double result = 0;
  for (; count < text.size(); count++) {
    char letter = text[count];
    int digit = 99;
    if (letter >= '0' && letter <= '9') {
      digit = letter - '0';
    } else if ((letter | 32) >= 'a' && (letter | 32) <= 'z') {
      digit = (letter | 32) - 'a' + 10;
    }
    if (digit >= radix) {
      break;
    }
    result = result * radix + digit;
  }
  if (count == 0) {
    return std::nan("");
  }
  if (result >= 0x1p53 && radix == 10) {
    result = readDecimal(text.substr(0, count));
  } else if (result >= 0x1p53 && (radix & (radix - 1)) == 0) {
    result = readRadix(text.substr(0, count), radix);
  }
  if (isNegative) {
    return -result;
  }
  return result;
}

double mero_parse_decimal(const char *data, int64_t packed) {
  std::string_view text = trimStart({data, static_cast<size_t>(bytesOf(packed))});
  size_t index = 0;
  auto skipDigits = [&]() {
    size_t start = index;
    while (index < text.size() && text[index] >= '0' && text[index] <= '9') {
      index++;
    }
    return index - start;
  };
  if (!text.empty() && (text[0] == '-' || text[0] == '+')) {
    index++;
  }
  if (text.substr(index).starts_with("Infinity")) {
    if (text[0] == '-') {
      return -HUGE_VAL;
    }
    return HUGE_VAL;
  }
  size_t digits = skipDigits();
  size_t end = index;
  if (index < text.size() && text[index] == '.') {
    index++;
    size_t places = skipDigits();
    if (digits + places > 0) {
      end = index;
    }
    digits += places;
  }
  if (digits == 0) {
    return std::nan("");
  }
  if (index < text.size() && (text[index] | 32) == 'e') {
    index++;
    if (index < text.size() && (text[index] == '-' || text[index] == '+')) {
      index++;
    }
    if (skipDigits() > 0) {
      end = index;
    }
  }
  return readDecimal(text.substr(0, end));
}

}
