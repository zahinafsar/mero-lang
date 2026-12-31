#pragma once

#include <bitset>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace trust {

struct CharacterSet {
  std::vector<std::pair<uint32_t, uint32_t>> ranges;
  std::bitset<128> ascii;
  bool isNegated = false;

  void add(uint32_t first, uint32_t last);
  bool contains(uint32_t character) const;
};

enum class PatternCode : uint8_t {
  Character,
  Any,
  Set,
  LineStart,
  LineEnd,
  Boundary,
  NotBoundary,
  Save,
  Back,
  Run,
  Split,
  Jump,
  StartLoop,
  Loop,
  EnterLoop,
  EndLoop,
  Look,
  EndLook,
  Match,
};

struct PatternStep {
  PatternCode code = PatternCode::Match;
  PatternCode single = PatternCode::Any;
  bool isLazy = false;
  bool isBackward = false;
  bool isNegated = false;
  uint32_t value = 0;
  uint32_t target = 0;
  uint32_t minimum = 0;
  uint32_t maximum = 0;
  uint32_t slot = 0;
  uint32_t firstGroup = 0;
  uint32_t lastGroup = 0;
};

class Pattern {
public:
  Pattern(std::string_view source, std::string_view flags);

  bool find(std::string_view text, size_t from);

  std::string problem;
  bool isGlobal = false;
  bool ignoresCase = false;
  bool isMultiline = false;
  bool matchesNewlines = false;
  bool isSticky = false;
  uint32_t groupCount = 1;
  std::vector<std::string> names;
  std::vector<int64_t> registers;

private:
  struct Choice {
    uint32_t step;
    uint32_t slot;
    int64_t position;
    int64_t limit;
  };

  std::vector<PatternStep> steps;
  std::vector<CharacterSet> sets;
  std::vector<Choice> choices;
  std::string prefix;
  std::bitset<256> firstBytes;
  bool hasFirstBytes = false;

  friend class PatternCompiler;

  bool run(std::string_view text, uint32_t start, int64_t &position);
  bool matchOne(const PatternStep &step, PatternCode code, std::string_view text, int64_t &position) const;
  void setRegister(uint32_t slot, int64_t value);
};

}
