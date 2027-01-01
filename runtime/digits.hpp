#pragma once

#include <string>

namespace mero {

struct Digits {
  std::string text;
  int exponent;
};

Digits roundDigits(double value, int count, bool isFixed);
std::string writeFixed(double value, int places);

}
