#pragma once

#include "ast.hpp"

#include <string>

namespace mero {

Module parse(const std::string &text, size_t file);
Module parseForeign(const std::string &text, size_t file, const std::string &name);

}
