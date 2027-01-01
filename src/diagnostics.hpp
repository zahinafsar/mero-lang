#pragma once

#include <stdexcept>
#include <string>

namespace trust {

struct Span {
  size_t offset = 0;
  int line = 1;
  int column = 1;
  size_t file = 0;
};

struct SourceFile {
  std::string path;
  std::string text;
};

class CompileError : public std::runtime_error {
public:
  CompileError(Span span, const std::string &message) : std::runtime_error(message), span(span) {}

  Span span;
  bool isPlaced = false;
  bool isSilent = false;
  bool isWarning = false;
};

std::string formatError(const SourceFile &source, const CompileError &error);

}
