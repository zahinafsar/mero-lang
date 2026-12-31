#pragma once

#include "memory.hpp"

#include <string>
#include <string_view>

namespace trust {

void setFailure(int code);
void setFailure(int code, std::string detail);
bool hasFailure();
void clearFailure();
double readDecimal(std::string_view text);
Text copyText(std::string_view text);
Text staticText(const char *text);
bool isInterrupted();
bool awaitReadable(int descriptor);

}
