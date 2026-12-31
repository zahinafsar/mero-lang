#include "pattern.hpp"

#include <algorithm>
#include <cstring>

namespace trust {

namespace {

constexpr uint32_t unlimited = UINT32_MAX;
constexpr uint32_t restoreStep = UINT32_MAX;
constexpr uint32_t largestCharacter = 0x10FFFF;

uint32_t foldCase(uint32_t character) {
  if (character < 128) {
    if (character >= 'A' && character <= 'Z') {
      return character + 32;
    }
    return character;
  }
  if (character == 0xB5) {
    return 0x3BC;
  }
  if ((character >= 0xC0 && character <= 0xDE && character != 0xD7) || (character >= 0x391 && character <= 0x3A9) ||
      (character >= 0x410 && character <= 0x42F)) {
    return character + 32;
  }
  if (character == 0x178) {
    return 0xFF;
  }
  if (character == 0x3C2) {
    return 0x3C3;
  }
  if (character >= 0x400 && character <= 0x40F) {
    return character + 80;
  }
  if (character >= 0x531 && character <= 0x556) {
    return character + 48;
  }
  bool isEvenUpper = (character >= 0x100 && character <= 0x12F) || (character >= 0x132 && character <= 0x137) ||
                     (character >= 0x14A && character <= 0x177) || (character >= 0x460 && character <= 0x481) ||
                     (character >= 0x48A && character <= 0x4BF) || (character >= 0x4D0 && character <= 0x52F) ||
                     (character >= 0x1E00 && character <= 0x1E95) || (character >= 0x1EA0 && character <= 0x1EFF);
  bool isOddUpper = (character >= 0x139 && character <= 0x148) || (character >= 0x179 && character <= 0x17E);
  if ((isEvenUpper && character % 2 == 0) || (isOddUpper && character % 2 == 1)) {
    return character + 1;
  }
  return character;
}

bool isWordCharacter(uint32_t character) {
  return (character >= '0' && character <= '9') || (character >= 'A' && character <= 'Z') ||
         (character >= 'a' && character <= 'z') || character == '_';
}

bool isLineEnd(uint32_t character) {
  return character == '\n' || character == '\r' || character == 0x2028 || character == 0x2029;
}

uint32_t decode(std::string_view text, size_t position, size_t &size) {
  unsigned char lead = static_cast<unsigned char>(text[position]);
  size = 1;
  if (lead < 0xC0) {
    return lead;
  }
  size_t length = 2;
  uint32_t value = lead & 0x1F;
  if (lead >= 0xF0) {
    length = 4;
    value = lead & 0x07;
  } else if (lead >= 0xE0) {
    length = 3;
    value = lead & 0x0F;
  }
  if (position + length > text.size()) {
    return lead;
  }
  for (size_t index = 1; index < length; index++) {
    unsigned char next = static_cast<unsigned char>(text[position + index]);
    if ((next & 0xC0) != 0x80) {
      return lead;
    }
    value = (value << 6) | (next & 0x3F);
  }
  size = length;
  return value;
}

size_t stepBack(std::string_view text, size_t position) {
  for (size_t length = 1; length <= 4 && length <= position; length++) {
    size_t start = position - length;
    if ((static_cast<unsigned char>(text[start]) & 0xC0) == 0x80) {
      continue;
    }
    size_t size = 0;
    decode(text, start, size);
    if (size == length) {
      return start;
    }
    break;
  }
  return position - 1;
}

void encode(std::string &output, uint32_t character) {
  if (character < 0x80) {
    output += static_cast<char>(character);
  } else if (character < 0x800) {
    output += static_cast<char>(0xC0 | (character >> 6));
    output += static_cast<char>(0x80 | (character & 0x3F));
  } else if (character < 0x10000) {
    output += static_cast<char>(0xE0 | (character >> 12));
    output += static_cast<char>(0x80 | ((character >> 6) & 0x3F));
    output += static_cast<char>(0x80 | (character & 0x3F));
  } else {
    output += static_cast<char>(0xF0 | (character >> 18));
    output += static_cast<char>(0x80 | ((character >> 12) & 0x3F));
    output += static_cast<char>(0x80 | ((character >> 6) & 0x3F));
    output += static_cast<char>(0x80 | (character & 0x3F));
  }
}

enum class NodeKind {
  Empty,
  Character,
  Any,
  Set,
  LineStart,
  LineEnd,
  Boundary,
  NotBoundary,
  Group,
  Back,
  Sequence,
  Choice,
  Repeat,
  Look,
};

struct Node {
  NodeKind kind = NodeKind::Empty;
  uint32_t value = 0;
  uint32_t minimum = 0;
  uint32_t maximum = 0;
  uint32_t firstGroup = 0;
  uint32_t lastGroup = 0;
  bool isLazy = false;
  bool isNegated = false;
  bool isBackward = false;
  std::string name;
  std::vector<std::unique_ptr<Node>> children;
};

using NodePointer = std::unique_ptr<Node>;

NodePointer createNode(NodeKind kind, uint32_t value = 0) {
  auto node = std::make_unique<Node>();
  node->kind = kind;
  node->value = value;
  return node;
}

}

void CharacterSet::add(uint32_t first, uint32_t last) {
  ranges.emplace_back(first, last);
  for (uint32_t character = first; character <= last && character < 128; character++) {
    ascii.set(character);
  }
}

bool CharacterSet::contains(uint32_t character) const {
  if (character < 128) {
    return ascii[character] != isNegated;
  }
  for (const auto &[first, last] : ranges) {
    if (character >= first && character <= last) {
      return !isNegated;
    }
  }
  return isNegated;
}

class PatternCompiler {
public:
  PatternCompiler(Pattern &pattern, std::string_view source) : pattern(pattern), source(source) {}

  void run() {
    pattern.names.emplace_back();
    NodePointer root = parseChoice();
    if (hasFailed()) {
      return;
    }
    if (position < source.size()) {
      fail("there is a ')' without a '('");
      return;
    }
    for (Node *node : references) {
      if (!node->name.empty()) {
        auto found = std::find(pattern.names.begin(), pattern.names.end(), node->name);
        if (found == pattern.names.end()) {
          fail("there is no group called '" + node->name + "'");
          return;
        }
        node->value = static_cast<uint32_t>(found - pattern.names.begin());
      } else if (node->value >= pattern.groupCount) {
        fail("there is no group " + std::to_string(node->value));
        return;
      }
    }
    slots = pattern.groupCount * 2;
    emitSave(0);
    emit(*root, false);
    emitSave(1);
    add(PatternCode::Match);
    if (pattern.steps.size() > maximumSteps) {
      fail("this regular expression is too large");
    }
    pattern.registers.assign(slots, -1);
    if (!pattern.ignoresCase) {
      collectPrefix(*root);
    }
    std::bitset<256> bytes;
    if (!collectFirst(*root, bytes)) {
      pattern.firstBytes = bytes;
      pattern.hasFirstBytes = true;
    }
  }

private:
  static constexpr size_t maximumSteps = 200000;

  Pattern &pattern;
  std::string_view source;
  size_t position = 0;
  uint32_t slots = 0;
  int depth = 0;
  std::vector<Node *> references;

  bool hasFailed() const {
    return !pattern.problem.empty();
  }

  void fail(const std::string &message) {
    if (!hasFailed()) {
      pattern.problem = message;
    }
    position = source.size();
  }

  bool atEnd() const {
    return position >= source.size();
  }

  char peek(size_t distance = 0) const {
    if (position + distance >= source.size()) {
      return '\0';
    }
    return source[position + distance];
  }

  bool accept(std::string_view text) {
    if (!source.substr(position).starts_with(text)) {
      return false;
    }
    position += text.size();
    return true;
  }

  uint32_t takeCharacter() {
    size_t size = 0;
    uint32_t character = decode(source, position, size);
    position += size;
    return character;
  }

  NodePointer parseChoice() {
    depth++;
    if (depth > 200) {
      fail("this regular expression is nested too deeply");
    }
    std::vector<NodePointer> options;
    options.push_back(parseSequence());
    while (accept("|")) {
      options.push_back(parseSequence());
    }
    depth--;
    if (options.size() == 1) {
      return std::move(options[0]);
    }
    NodePointer node = createNode(NodeKind::Choice);
    node->children = std::move(options);
    return node;
  }

  NodePointer parseSequence() {
    NodePointer node = createNode(NodeKind::Sequence);
    while (!atEnd() && peek() != '|' && peek() != ')') {
      uint32_t firstGroup = pattern.groupCount;
      NodePointer part = parsePart();
      if (hasFailed()) {
        return node;
      }
      node->children.push_back(parseRepeat(std::move(part), firstGroup));
    }
    return node;
  }

  bool readCount(uint32_t &count) {
    if (peek() < '0' || peek() > '9') {
      return false;
    }
    uint64_t value = 0;
    while (peek() >= '0' && peek() <= '9') {
      value = std::min<uint64_t>(value * 10 + static_cast<uint64_t>(peek() - '0'), unlimited);
      position++;
    }
    count = static_cast<uint32_t>(value);
    return true;
  }

  bool readBraces(uint32_t &minimum, uint32_t &maximum) {
    size_t start = position;
    position++;
    if (readCount(minimum)) {
      maximum = minimum;
      if (accept(",")) {
        maximum = unlimited;
        readCount(maximum);
      }
      if (accept("}")) {
        return true;
      }
    }
    position = start;
    return false;
  }

  NodePointer parseRepeat(NodePointer part, uint32_t firstGroup) {
    uint32_t minimum = 0;
    uint32_t maximum = unlimited;
    if (accept("+")) {
      minimum = 1;
    } else if (accept("?")) {
      maximum = 1;
    } else if (!accept("*") && (peek() != '{' || !readBraces(minimum, maximum))) {
      return part;
    }
    if (minimum > maximum) {
      fail("the numbers in {...} are in the wrong order");
      return part;
    }
    bool canRepeat = part->kind != NodeKind::LineStart && part->kind != NodeKind::LineEnd &&
                     part->kind != NodeKind::Boundary && part->kind != NodeKind::NotBoundary &&
                     (part->kind != NodeKind::Look || !part->isBackward);
    if (!canRepeat) {
      fail("there is nothing to repeat here");
      return part;
    }
    NodePointer node = createNode(NodeKind::Repeat);
    node->minimum = minimum;
    node->maximum = maximum;
    node->firstGroup = firstGroup;
    node->lastGroup = pattern.groupCount;
    node->isLazy = accept("?");
    node->children.push_back(std::move(part));
    if (peek() == '*' || peek() == '+' || peek() == '?') {
      fail("there is nothing to repeat here");
    }
    return node;
  }

  std::string readName() {
    std::string name;
    while (!atEnd() && peek() != '>') {
      char character = peek();
      bool isValid = isWordCharacter(static_cast<unsigned char>(character)) || character == '$' ||
                     static_cast<unsigned char>(character) >= 0x80;
      bool startsWithDigit = name.empty() && character >= '0' && character <= '9';
      if (!isValid || startsWithDigit) {
        break;
      }
      name += character;
      position++;
    }
    if (name.empty() || !accept(">")) {
      fail("a group name must look like (?<name>...)");
    }
    return name;
  }

  NodePointer parseGroup() {
    NodePointer node = createNode(NodeKind::Group);
    if (accept("?:")) {
      node = parseChoice();
    } else if (accept("?=") || accept("?!") || accept("?<=") || accept("?<!")) {
      node->kind = NodeKind::Look;
      node->isNegated = source[position - 1] == '!';
      node->isBackward = source[position - 2] == '<';
      node->firstGroup = pattern.groupCount;
      node->children.push_back(parseChoice());
      node->lastGroup = pattern.groupCount;
    } else {
      std::string name;
      if (accept("?<")) {
        name = readName();
        if (!name.empty() && std::find(pattern.names.begin(), pattern.names.end(), name) != pattern.names.end()) {
          fail("two groups are called '" + name + "'");
        }
      } else if (peek() == '?') {
        fail("this kind of group is not supported");
      }
      node->value = pattern.groupCount;
      pattern.groupCount++;
      pattern.names.push_back(name);
      node->children.push_back(parseChoice());
    }
    if (!hasFailed() && !accept(")")) {
      fail("a ')' is missing");
    }
    return node;
  }

  static void addDigits(CharacterSet &set) {
    set.add('0', '9');
  }

  static void addWords(CharacterSet &set) {
    set.add('0', '9');
    set.add('A', 'Z');
    set.add('_', '_');
    set.add('a', 'z');
  }

  static void addSpaces(CharacterSet &set) {
    set.add('\t', '\r');
    set.add(' ', ' ');
    set.add(0xA0, 0xA0);
    set.add(0x1680, 0x1680);
    set.add(0x2000, 0x200A);
    set.add(0x2028, 0x2029);
    set.add(0x202F, 0x202F);
    set.add(0x205F, 0x205F);
    set.add(0x3000, 0x3000);
    set.add(0xFEFF, 0xFEFF);
  }

  static void addOthers(CharacterSet &set, CharacterSet excluded) {
    std::sort(excluded.ranges.begin(), excluded.ranges.end());
    uint32_t next = 0;
    for (const auto &[first, last] : excluded.ranges) {
      if (first > next) {
        set.add(next, first - 1);
      }
      next = last + 1;
    }
    set.add(next, largestCharacter);
  }

  bool addShorthand(CharacterSet &set, char letter) {
    CharacterSet found;
    char kind = static_cast<char>(letter | 32);
    if (kind == 'd') {
      addDigits(found);
    } else if (kind == 'w') {
      addWords(found);
    } else if (kind == 's') {
      addSpaces(found);
    } else {
      return false;
    }
    if (letter < 'a') {
      addOthers(set, found);
      return true;
    }
    for (const auto &[first, last] : found.ranges) {
      set.add(first, last);
    }
    return true;
  }

  bool readHex(size_t count, uint32_t &value) {
    value = 0;
    for (size_t index = 0; index < count; index++) {
      char digit = peek(index);
      uint32_t part = 0;
      if (digit >= '0' && digit <= '9') {
        part = static_cast<uint32_t>(digit - '0');
      } else if ((digit | 32) >= 'a' && (digit | 32) <= 'f') {
        part = static_cast<uint32_t>((digit | 32) - 'a' + 10);
      } else {
        return false;
      }
      value = value * 16 + part;
    }
    position += count;
    return true;
  }

  uint32_t readUnicode() {
    uint32_t value = 0;
    if (accept("{")) {
      size_t length = 0;
      while (position + length < source.size() && peek(length) != '}' && length < 7) {
        length++;
      }
      if (length == 0 || !readHex(length, value) || !accept("}") || value > largestCharacter) {
        fail("this \\u escape is not valid");
      }
      return value;
    }
    if (!readHex(4, value)) {
      fail("this \\u escape is not valid");
      return 0;
    }
    if (value >= 0xD800 && value < 0xDC00 && peek() == '\\' && peek(1) == 'u') {
      size_t start = position;
      position += 2;
      uint32_t low = 0;
      if (readHex(4, low) && low >= 0xDC00 && low < 0xE000) {
        return 0x10000 + ((value - 0xD800) << 10) + (low - 0xDC00);
      }
      position = start;
    }
    return value;
  }

  uint32_t readEscape(bool isInSet) {
    char letter = peek();
    uint32_t character = takeCharacter();
    uint32_t value = 0;
    switch (letter) {
    case 'n':
      return '\n';
    case 't':
      return '\t';
    case 'r':
      return '\r';
    case 'v':
      return '\v';
    case 'f':
      return '\f';
    case '0':
      if (peek() >= '0' && peek() <= '9') {
        fail("octal escapes are not supported");
      }
      return 0;
    case 'c':
      if ((peek() | 32) >= 'a' && (peek() | 32) <= 'z') {
        return takeCharacter() % 32;
      }
      fail("this \\c escape is not valid");
      return 0;
    case 'x':
      if (!readHex(2, value)) {
        fail("this \\x escape is not valid");
      }
      return value;
    case 'u':
      return readUnicode();
    case 'p':
    case 'P':
      fail("\\p{...} is not supported yet");
      return 0;
    default:
      break;
    }
    if (isInSet && letter == 'b') {
      return '\b';
    }
    if (character < 128 && isWordCharacter(character)) {
      fail(std::string("'\\") + letter + "' is not a known escape");
    }
    return character;
  }

  NodePointer addSet(CharacterSet set) {
    if (pattern.ignoresCase) {
      std::vector<std::pair<uint32_t, uint32_t>> ranges = set.ranges;
      for (const auto &[first, last] : ranges) {
        for (uint32_t character = first; character <= last && character <= 0x1EFF; character++) {
          uint32_t folded = foldCase(character);
          if (folded != character) {
            set.add(folded, folded);
          }
        }
      }
    }
    pattern.sets.push_back(std::move(set));
    return createNode(NodeKind::Set, static_cast<uint32_t>(pattern.sets.size() - 1));
  }

  NodePointer parseSet() {
    CharacterSet set;
    set.isNegated = accept("^");
    while (!hasFailed() && !accept("]")) {
      if (atEnd()) {
        fail("a ']' is missing");
        break;
      }
      bool isShorthand = false;
      uint32_t first = readSetCharacter(set, isShorthand);
      if (peek() != '-' || peek(1) == ']' || position + 1 >= source.size()) {
        if (!isShorthand) {
          set.add(first, first);
        }
        continue;
      }
      position++;
      bool isLastShorthand = false;
      uint32_t last = readSetCharacter(set, isLastShorthand);
      if (isShorthand || isLastShorthand) {
        set.add('-', '-');
        if (!isShorthand) {
          set.add(first, first);
        }
        if (!isLastShorthand) {
          set.add(last, last);
        }
      } else if (first > last) {
        fail("a range in [...] is in the wrong order");
      } else {
        set.add(first, last);
      }
    }
    return addSet(std::move(set));
  }

  uint32_t readSetCharacter(CharacterSet &set, bool &isShorthand) {
    if (!accept("\\")) {
      return takeCharacter();
    }
    if (atEnd()) {
      fail("there is nothing after the last '\\'");
      return 0;
    }
    if (addShorthand(set, peek())) {
      position++;
      isShorthand = true;
      return 0;
    }
    return readEscape(true);
  }

  NodePointer parsePart() {
    if (accept("(")) {
      return parseGroup();
    }
    if (accept("[")) {
      return parseSet();
    }
    if (accept("^")) {
      return createNode(NodeKind::LineStart);
    }
    if (accept("$")) {
      return createNode(NodeKind::LineEnd);
    }
    if (accept(".")) {
      return createNode(NodeKind::Any);
    }
    if (peek() == '*' || peek() == '+' || peek() == '?') {
      fail("there is nothing to repeat here");
      return createNode(NodeKind::Empty);
    }
    if (peek() == '{') {
      uint32_t minimum = 0;
      uint32_t maximum = 0;
      if (readBraces(minimum, maximum)) {
        fail("there is nothing to repeat here");
      }
    }
    if (!accept("\\")) {
      return createNode(NodeKind::Character, normalize(takeCharacter()));
    }
    if (atEnd()) {
      fail("there is nothing after the last '\\'");
      return createNode(NodeKind::Empty);
    }
    if (accept("b")) {
      return createNode(NodeKind::Boundary);
    }
    if (accept("B")) {
      return createNode(NodeKind::NotBoundary);
    }
    if (accept("k")) {
      NodePointer node = createNode(NodeKind::Back);
      if (!accept("<")) {
        fail("\\k needs a group name, such as \\k<name>");
        return node;
      }
      node->name = readName();
      references.push_back(node.get());
      return node;
    }
    if (peek() >= '1' && peek() <= '9') {
      NodePointer node = createNode(NodeKind::Back);
      readCount(node->value);
      references.push_back(node.get());
      return node;
    }
    CharacterSet set;
    if (addShorthand(set, peek())) {
      position++;
      return addSet(std::move(set));
    }
    return createNode(NodeKind::Character, normalize(readEscape(false)));
  }

  uint32_t normalize(uint32_t character) const {
    if (pattern.ignoresCase) {
      return foldCase(character);
    }
    return character;
  }

  PatternStep &add(PatternCode code, uint32_t value = 0) {
    PatternStep step;
    step.code = code;
    step.value = value;
    pattern.steps.push_back(step);
    return pattern.steps.back();
  }

  uint32_t next() const {
    return static_cast<uint32_t>(pattern.steps.size());
  }

  void emitSave(uint32_t slot) {
    add(PatternCode::Save).slot = slot;
  }

  static bool isSingle(const Node &node) {
    return node.kind == NodeKind::Character || node.kind == NodeKind::Any || node.kind == NodeKind::Set;
  }

  static PatternCode singleCode(const Node &node) {
    if (node.kind == NodeKind::Character) {
      return PatternCode::Character;
    }
    if (node.kind == NodeKind::Any) {
      return PatternCode::Any;
    }
    return PatternCode::Set;
  }

  void emit(const Node &node, bool isBackward) {
    if (pattern.steps.size() > maximumSteps) {
      return;
    }
    switch (node.kind) {
    case NodeKind::Empty:
      return;
    case NodeKind::Character:
    case NodeKind::Any:
    case NodeKind::Set:
      add(singleCode(node), node.value).isBackward = isBackward;
      return;
    case NodeKind::LineStart:
      add(PatternCode::LineStart);
      return;
    case NodeKind::LineEnd:
      add(PatternCode::LineEnd);
      return;
    case NodeKind::Boundary:
      add(PatternCode::Boundary);
      return;
    case NodeKind::NotBoundary:
      add(PatternCode::NotBoundary);
      return;
    case NodeKind::Back:
      add(PatternCode::Back, node.value).isBackward = isBackward;
      return;
    case NodeKind::Group: {
      uint32_t slot = node.value * 2;
      uint32_t offset = 0;
      if (isBackward) {
        offset = 1;
      }
      emitSave(slot + offset);
      emit(*node.children[0], isBackward);
      emitSave(slot + 1 - offset);
      return;
    }
    case NodeKind::Sequence:
      if (isBackward) {
        for (size_t index = node.children.size(); index > 0; index--) {
          emit(*node.children[index - 1], isBackward);
        }
      } else {
        for (const NodePointer &child : node.children) {
          emit(*child, isBackward);
        }
      }
      return;
    case NodeKind::Choice: {
      std::vector<uint32_t> jumps;
      for (size_t index = 0; index < node.children.size(); index++) {
        bool isLast = index + 1 == node.children.size();
        uint32_t split = next();
        if (!isLast) {
          add(PatternCode::Split);
        }
        emit(*node.children[index], isBackward);
        if (!isLast) {
          jumps.push_back(next());
          add(PatternCode::Jump);
          pattern.steps[split].target = next();
        }
      }
      for (uint32_t jump : jumps) {
        pattern.steps[jump].target = next();
      }
      return;
    }
    case NodeKind::Look: {
      uint32_t look = next();
      PatternStep &step = add(PatternCode::Look);
      step.isNegated = node.isNegated;
      emit(*node.children[0], node.isBackward);
      add(PatternCode::EndLook);
      pattern.steps[look].target = next();
      return;
    }
    case NodeKind::Repeat:
      emitRepeat(node, isBackward);
      return;
    }
  }

  void emitRepeat(const Node &node, bool isBackward) {
    const Node &child = *node.children[0];
    if (isSingle(child)) {
      PatternStep &step = add(PatternCode::Run, child.value);
      step.single = singleCode(child);
      step.minimum = node.minimum;
      step.maximum = node.maximum;
      step.isLazy = node.isLazy;
      step.isBackward = isBackward;
      return;
    }
    uint32_t slot = slots;
    slots += 2;
    add(PatternCode::StartLoop).slot = slot;
    uint32_t loop = next();
    PatternStep &step = add(PatternCode::Loop);
    step.slot = slot;
    step.minimum = node.minimum;
    step.maximum = node.maximum;
    step.isLazy = node.isLazy;
    PatternStep &enter = add(PatternCode::EnterLoop);
    enter.slot = slot;
    enter.firstGroup = node.firstGroup;
    enter.lastGroup = node.lastGroup;
    emit(child, isBackward);
    PatternStep &end = add(PatternCode::EndLoop);
    end.slot = slot;
    end.minimum = node.minimum;
    end.target = loop;
    pattern.steps[loop].target = next();
  }

  bool collectPrefix(const Node &node) {
    if (node.kind == NodeKind::Character) {
      encode(pattern.prefix, node.value);
      return true;
    }
    if (node.kind != NodeKind::Sequence) {
      return false;
    }
    for (const NodePointer &child : node.children) {
      if (!collectPrefix(*child)) {
        return false;
      }
    }
    return true;
  }

  static void addAll(std::bitset<256> &bytes) {
    bytes.set();
  }

  void addCharacter(std::bitset<256> &bytes, uint32_t character) const {
    if (character >= 128) {
      for (size_t byte = 128; byte < 256; byte++) {
        bytes.set(byte);
      }
      return;
    }
    bytes.set(character);
    if (pattern.ignoresCase) {
      if (character >= 'a' && character <= 'z') {
        bytes.set(character - 32);
      }
    }
  }

  bool collectFirst(const Node &node, std::bitset<256> &bytes) const {
    switch (node.kind) {
    case NodeKind::Character:
      addCharacter(bytes, node.value);
      return false;
    case NodeKind::Any:
      addAll(bytes);
      return false;
    case NodeKind::Set: {
      const CharacterSet &set = pattern.sets[node.value];
      for (uint32_t character = 0; character < 128; character++) {
        uint32_t folded = character;
        if (pattern.ignoresCase) {
          folded = foldCase(character);
        }
        if (set.contains(folded)) {
          bytes.set(character);
        }
      }
      addCharacter(bytes, 128);
      return false;
    }
    case NodeKind::Group:
      return collectFirst(*node.children[0], bytes);
    case NodeKind::Sequence:
      for (const NodePointer &child : node.children) {
        if (!collectFirst(*child, bytes)) {
          return false;
        }
      }
      return true;
    case NodeKind::Choice: {
      bool isEmpty = false;
      for (const NodePointer &child : node.children) {
        isEmpty = collectFirst(*child, bytes) || isEmpty;
      }
      return isEmpty;
    }
    case NodeKind::Repeat:
      return collectFirst(*node.children[0], bytes) || node.minimum == 0;
    case NodeKind::Back:
      addAll(bytes);
      return true;
    default:
      return true;
    }
  }
};

Pattern::Pattern(std::string_view source, std::string_view flags) {
  for (size_t index = 0; index < flags.size(); index++) {
    char flag = flags[index];
    if (flags.find(flag, index + 1) != std::string_view::npos) {
      problem = std::string("the flag '") + flag + "' is given twice";
      return;
    }
    if (flag == 'g') {
      isGlobal = true;
    } else if (flag == 'i') {
      ignoresCase = true;
    } else if (flag == 'm') {
      isMultiline = true;
    } else if (flag == 's') {
      matchesNewlines = true;
    } else if (flag == 'y') {
      isSticky = true;
    } else if (flag != 'u') {
      problem = std::string("the flag '") + flag + "' is not supported";
      return;
    }
  }
  PatternCompiler(*this, source).run();
}

bool Pattern::matchOne(const PatternStep &step, PatternCode code, std::string_view text, int64_t &position) const {
  size_t size = 0;
  size_t start = static_cast<size_t>(position);
  if (step.isBackward) {
    if (position == 0) {
      return false;
    }
    start = stepBack(text, start);
  } else if (start >= text.size()) {
    return false;
  }
  uint32_t character = decode(text, start, size);
  if (code == PatternCode::Any) {
    if (!matchesNewlines && isLineEnd(character)) {
      return false;
    }
  } else {
    if (ignoresCase) {
      character = foldCase(character);
    }
    if (code == PatternCode::Character) {
      if (character != step.value) {
        return false;
      }
    } else if (!sets[step.value].contains(character)) {
      return false;
    }
  }
  if (step.isBackward) {
    position = static_cast<int64_t>(start);
  } else {
    position = static_cast<int64_t>(start + size);
  }
  return true;
}

void Pattern::setRegister(uint32_t slot, int64_t value) {
  if (registers[slot] != value) {
    choices.push_back({restoreStep, slot, registers[slot], 0});
    registers[slot] = value;
  }
}

bool Pattern::run(std::string_view text, uint32_t start, int64_t &position) {
  size_t base = choices.size();
  uint32_t current = start;
  int64_t length = static_cast<int64_t>(text.size());
  while (true) {
    const PatternStep &step = steps[current];
    bool matches = true;
    current++;
    switch (step.code) {
    case PatternCode::Character:
    case PatternCode::Any:
    case PatternCode::Set:
      matches = matchOne(step, step.code, text, position);
      break;
    case PatternCode::LineStart:
      matches = position == 0 || (isMultiline && isLineEnd(static_cast<unsigned char>(text[static_cast<size_t>(position - 1)])));
      if (!matches && isMultiline) {
        size_t size = 0;
        matches = isLineEnd(decode(text, stepBack(text, static_cast<size_t>(position)), size));
      }
      break;
    case PatternCode::LineEnd: {
      size_t size = 0;
      matches = position == length || (isMultiline && isLineEnd(decode(text, static_cast<size_t>(position), size)));
      break;
    }
    case PatternCode::Boundary:
    case PatternCode::NotBoundary: {
      bool isBefore = position > 0 && isWordCharacter(static_cast<unsigned char>(text[static_cast<size_t>(position - 1)]));
      bool isAfter = position < length && isWordCharacter(static_cast<unsigned char>(text[static_cast<size_t>(position)]));
      matches = (isBefore != isAfter) == (step.code == PatternCode::Boundary);
      break;
    }
    case PatternCode::Save:
      setRegister(step.slot, position);
      break;
    case PatternCode::Back: {
      int64_t first = registers[step.value * 2];
      int64_t last = registers[step.value * 2 + 1];
      if (first == -1 || last == -1) {
        break;
      }
      std::string_view wanted = text.substr(static_cast<size_t>(first), static_cast<size_t>(last - first));
      int64_t from = position;
      if (step.isBackward) {
        from = position - (last - first);
      }
      if (!ignoresCase) {
        matches = from >= 0 && text.substr(static_cast<size_t>(from)).starts_with(wanted);
        if (matches && step.isBackward) {
          position = from;
        } else if (matches) {
          position += last - first;
        }
        break;
      }
      size_t offset = 0;
      if (from < 0) {
        matches = false;
      }
      size_t other = static_cast<size_t>(std::max<int64_t>(from, 0));
      while (matches && offset < wanted.size()) {
        size_t size = 0;
        size_t otherSize = 0;
        matches = other < text.size() && foldCase(decode(wanted, offset, size)) == foldCase(decode(text, other, otherSize));
        offset += size;
        other += otherSize;
      }
      if (matches && step.isBackward) {
        position = from;
      } else if (matches) {
        position = static_cast<int64_t>(other);
      }
      break;
    }
    case PatternCode::Run: {
      uint32_t count = 0;
      while (count < step.minimum && matches) {
        matches = matchOne(step, step.single, text, position);
        count++;
      }
      if (!matches || step.minimum == step.maximum) {
        break;
      }
      if (step.isLazy) {
        choices.push_back({current - 1, count, position, 0});
        break;
      }
      int64_t limit = position;
      while (count < step.maximum && matchOne(step, step.single, text, position)) {
        count++;
      }
      if (position != limit) {
        choices.push_back({current - 1, 0, position, limit});
      }
      break;
    }
    case PatternCode::Split:
      choices.push_back({step.target, 0, position, -1});
      break;
    case PatternCode::Jump:
      current = step.target;
      break;
    case PatternCode::StartLoop:
      setRegister(step.slot, 0);
      break;
    case PatternCode::Loop: {
      int64_t count = registers[step.slot];
      if (count < step.minimum) {
        break;
      }
      if (step.maximum != unlimited && count >= step.maximum) {
        current = step.target;
      } else if (step.isLazy) {
        choices.push_back({current, 0, position, -1});
        current = step.target;
      } else {
        choices.push_back({step.target, 0, position, -1});
      }
      break;
    }
    case PatternCode::EnterLoop:
      setRegister(step.slot, registers[step.slot] + 1);
      setRegister(step.slot + 1, position);
      for (uint32_t group = step.firstGroup; group < step.lastGroup; group++) {
        setRegister(group * 2, -1);
        setRegister(group * 2 + 1, -1);
      }
      break;
    case PatternCode::EndLoop:
      matches = position != registers[step.slot + 1] || registers[step.slot] <= step.minimum;
      current = step.target;
      break;
    case PatternCode::Look: {
      size_t mark = choices.size();
      int64_t inner = position;
      bool isFound = run(text, current, inner);
      if (isFound && !step.isNegated) {
        size_t kept = mark;
        for (size_t index = mark; index < choices.size(); index++) {
          if (choices[index].step == restoreStep) {
            choices[kept] = choices[index];
            kept++;
          }
        }
        choices.resize(kept);
      } else {
        while (choices.size() > mark) {
          if (choices.back().step == restoreStep) {
            registers[choices.back().slot] = choices.back().position;
          }
          choices.pop_back();
        }
      }
      matches = isFound != step.isNegated;
      current = step.target;
      break;
    }
    case PatternCode::EndLook:
    case PatternCode::Match:
      return true;
    }
    if (matches) {
      continue;
    }
    while (true) {
      if (choices.size() == base) {
        return false;
      }
      Choice &choice = choices.back();
      if (choice.step == restoreStep) {
        registers[choice.slot] = choice.position;
        choices.pop_back();
        continue;
      }
      if (choice.limit == -1) {
        current = choice.step;
        position = choice.position;
        choices.pop_back();
        break;
      }
      const PatternStep &repeat = steps[choice.step];
      current = choice.step + 1;
      if (repeat.isLazy) {
        position = choice.position;
        if (choice.slot >= repeat.maximum || !matchOne(repeat, repeat.single, text, position)) {
          choices.pop_back();
          continue;
        }
        choice.position = position;
        choice.slot++;
        break;
      }
      if (repeat.isBackward) {
        size_t size = 0;
        decode(text, static_cast<size_t>(choice.position), size);
        choice.position += static_cast<int64_t>(size);
      } else {
        choice.position = static_cast<int64_t>(stepBack(text, static_cast<size_t>(choice.position)));
      }
      position = choice.position;
      if (position == choice.limit) {
        choices.pop_back();
      }
      break;
    }
  }
}

bool Pattern::find(std::string_view text, size_t from) {
  size_t start = from;
  while (start <= text.size()) {
    if (!isSticky) {
      if (!prefix.empty()) {
        start = text.find(prefix, start);
        if (start == std::string_view::npos) {
          return false;
        }
      } else if (hasFirstBytes) {
        while (start < text.size() && !firstBytes[static_cast<unsigned char>(text[start])]) {
          start++;
        }
        if (start == text.size()) {
          return false;
        }
      }
    }
    std::fill(registers.begin(), registers.end(), -1);
    choices.clear();
    int64_t position = static_cast<int64_t>(start);
    if (run(text, 0, position)) {
      choices.clear();
      return true;
    }
    if (isSticky || start == text.size()) {
      return false;
    }
    size_t size = 0;
    decode(text, start, size);
    start += size;
  }
  return false;
}

}
