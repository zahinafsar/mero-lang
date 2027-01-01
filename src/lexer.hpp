#pragma once

#include "diagnostics.hpp"
#include "types.hpp"

#include <string>
#include <vector>

namespace trust {

enum class TokenKind {
  End,
  Identifier,
  Keyword,
  Number,
  String,
  Punctuator,
  Template,
  Pattern,
};

struct Token {
  TokenKind kind = TokenKind::End;
  std::string text;
  Span span;
  size_t end = 0;
  bool newlineBefore = false;
  NumericConstant number;
  std::string flags;
  bool startsTemplate = false;
  bool endsTemplate = false;
};

std::vector<Token> tokenize(const std::string &text, size_t file);

}
