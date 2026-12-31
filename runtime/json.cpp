#include "system.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

using namespace trust;

namespace trust {

std::string formatNumber(double value);

}

namespace {

constexpr int maximumDepth = 1000;

enum class NodeKind : uint8_t {
  Null,
  True,
  False,
  Number,
  String,
  Array,
  Object,
};

struct Node {
  NodeKind kind = NodeKind::Null;
  bool hasEscapes = false;
  bool isSkipped = false;
  uint32_t start = 0;
  uint32_t length = 0;
  uint32_t next = 0;
  uint32_t count = 0;
  uint32_t choice = 0;
  uint32_t slots = 0;
};

struct Document {
  std::string_view text;
  std::vector<Node> nodes;
  std::vector<int32_t> slots;
};

thread_local std::string problem;

void appendCharacter(std::string &output, uint32_t character) {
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

uint32_t readHex(std::string_view text) {
  uint32_t value = 0;
  std::from_chars(text.data(), text.data() + text.size(), value, 16);
  return value;
}

std::string decodeText(std::string_view raw) {
  std::string result;
  result.reserve(raw.size());
  size_t index = 0;
  while (index < raw.size()) {
    size_t slash = std::min(raw.find('\\', index), raw.size());
    result += raw.substr(index, slash - index);
    if (slash == raw.size()) {
      break;
    }
    char letter = raw[slash + 1];
    index = slash + 2;
    switch (letter) {
    case 'b':
      result += '\b';
      break;
    case 'f':
      result += '\f';
      break;
    case 'n':
      result += '\n';
      break;
    case 'r':
      result += '\r';
      break;
    case 't':
      result += '\t';
      break;
    case 'u': {
      uint32_t value = readHex(raw.substr(index, 4));
      index += 4;
      if (value >= 0xD800 && value < 0xDC00 && raw.substr(index).starts_with("\\u")) {
        uint32_t low = readHex(raw.substr(index + 2, 4));
        if (low >= 0xDC00 && low < 0xE000) {
          value = 0x10000 + ((value - 0xD800) << 10) + (low - 0xDC00);
          index += 6;
        }
      }
      if (value >= 0xD800 && value < 0xE000) {
        value = 0xFFFD;
      }
      appendCharacter(result, value);
      break;
    }
    default:
      result += letter;
      break;
    }
  }
  return result;
}

class DocumentParser {
public:
  explicit DocumentParser(Document &document) : document(document), text(document.text) {}

  bool run() {
    skipSpaces();
    if (!readValue(0)) {
      return false;
    }
    skipSpaces();
    if (position < text.size()) {
      return fail();
    }
    return true;
  }

private:
  Document &document;
  std::string_view text;
  size_t position = 0;

  bool failWith(const std::string &message) {
    size_t line = 1;
    size_t column = 1;
    for (size_t index = 0; index < position && index < text.size(); index++) {
      if (text[index] == '\n') {
        line++;
        column = 1;
      } else if ((static_cast<unsigned char>(text[index]) & 0xC0) != 0x80) {
        column++;
      }
    }
    problem = "the JSON is not valid at line " + std::to_string(line) + ", column " + std::to_string(column) + ": " + message;
    return false;
  }

  bool fail() {
    if (position >= text.size()) {
      return failWith("it ends too early");
    }
    size_t length = 1;
    while (position + length < text.size() && (static_cast<unsigned char>(text[position + length]) & 0xC0) == 0x80) {
      length++;
    }
    if (static_cast<unsigned char>(text[position]) < 32) {
      return failWith("a control character is not allowed here");
    }
    return failWith("'" + std::string(text.substr(position, length)) + "' is not allowed here");
  }

  char peek() const {
    if (position >= text.size()) {
      return '\0';
    }
    return text[position];
  }

  void skipSpaces() {
    while (position < text.size()) {
      char character = text[position];
      if (character != ' ' && character != '\n' && character != '\r' && character != '\t') {
        return;
      }
      position++;
    }
  }

  uint32_t add(NodeKind kind) {
    Node node;
    node.kind = kind;
    node.start = static_cast<uint32_t>(position);
    document.nodes.push_back(node);
    return static_cast<uint32_t>(document.nodes.size() - 1);
  }

  void close(uint32_t index) {
    Node &node = document.nodes[index];
    node.length = static_cast<uint32_t>(position) - node.start;
    node.next = static_cast<uint32_t>(document.nodes.size());
  }

  bool readWord(std::string_view word, NodeKind kind) {
    uint32_t index = add(kind);
    for (char letter : word) {
      if (peek() != letter) {
        return fail();
      }
      position++;
    }
    close(index);
    return true;
  }

  bool readDigits() {
    if (peek() < '0' || peek() > '9') {
      return fail();
    }
    while (peek() >= '0' && peek() <= '9') {
      position++;
    }
    return true;
  }

  bool readNumber() {
    uint32_t index = add(NodeKind::Number);
    if (peek() == '-') {
      position++;
    }
    if (peek() == '0') {
      position++;
    } else if (!readDigits()) {
      return false;
    }
    if (peek() == '.') {
      position++;
      if (!readDigits()) {
        return false;
      }
    }
    if (peek() == 'e' || peek() == 'E') {
      position++;
      if (peek() == '+' || peek() == '-') {
        position++;
      }
      if (!readDigits()) {
        return false;
      }
    }
    close(index);
    return true;
  }

  bool readString() {
    if (peek() != '"') {
      return fail();
    }
    position++;
    uint32_t index = add(NodeKind::String);
    while (peek() != '"') {
      if (position >= text.size() || static_cast<unsigned char>(text[position]) < 32) {
        return fail();
      }
      if (text[position] != '\\') {
        position++;
        continue;
      }
      document.nodes[index].hasEscapes = true;
      position++;
      if (peek() == 'u') {
        position++;
        for (int count = 0; count < 4; count++) {
          if (std::isxdigit(static_cast<unsigned char>(peek())) == 0) {
            return fail();
          }
          position++;
        }
      } else if (peek() != '\0' && std::string_view("\"\\/bfnrt").find(peek()) != std::string_view::npos) {
        position++;
      } else {
        return fail();
      }
    }
    close(index);
    position++;
    return true;
  }

  bool readList(bool isObject, int depth) {
    char end = ']';
    NodeKind kind = NodeKind::Array;
    if (isObject) {
      end = '}';
      kind = NodeKind::Object;
    }
    if (depth >= maximumDepth) {
      return failWith("it is nested too deeply");
    }
    uint32_t index = add(kind);
    position++;
    skipSpaces();
    uint32_t count = 0;
    while (count > 0 || peek() != end) {
      if (isObject) {
        if (!readString()) {
          return false;
        }
        skipSpaces();
        if (peek() != ':') {
          return fail();
        }
        position++;
        skipSpaces();
      }
      if (!readValue(depth + 1)) {
        return false;
      }
      count++;
      skipSpaces();
      if (peek() != ',') {
        break;
      }
      position++;
      skipSpaces();
    }
    if (peek() != end) {
      return fail();
    }
    position++;
    close(index);
    document.nodes[index].count = count;
    return true;
  }

  bool readValue(int depth) {
    switch (peek()) {
    case '{':
      return readList(true, depth);
    case '[':
      return readList(false, depth);
    case '"':
      return readString();
    case 't':
      return readWord("true", NodeKind::True);
    case 'f':
      return readWord("false", NodeKind::False);
    case 'n':
      return readWord("null", NodeKind::Null);
    default:
      break;
    }
    if (peek() == '-' || (peek() >= '0' && peek() <= '9')) {
      return readNumber();
    }
    return fail();
  }
};

std::string_view rawText(const Document &document, const Node &node) {
  return document.text.substr(node.start, node.length);
}

std::string readText(const Document &document, const Node &node) {
  if (!node.hasEscapes) {
    return std::string(rawText(document, node));
  }
  return decodeText(rawText(document, node));
}

bool hasText(const Document &document, const Node &node, std::string_view wanted) {
  if (!node.hasEscapes) {
    return rawText(document, node) == wanted;
  }
  return decodeText(rawText(document, node)) == wanted;
}

double readDouble(const Document &document, const Node &node) {
  std::string raw(rawText(document, node));
  return std::strtod(raw.c_str(), nullptr);
}

template <typename Value> bool readWhole(const Document &document, const Node &node, Value &value) {
  std::string_view raw = rawText(document, node);
  auto [end, error] = std::from_chars(raw.data(), raw.data() + raw.size(), value);
  if (error == std::errc() && end == raw.data() + raw.size()) {
    return true;
  }
  double number = readDouble(document, node);
  double lower = static_cast<double>(std::numeric_limits<Value>::min());
  double upper = std::ldexp(1.0, std::numeric_limits<Value>::digits);
  if (std::trunc(number) != number || number < lower || number >= upper) {
    return false;
  }
  value = static_cast<Value>(number);
  return true;
}

enum class SchemaKind {
  None,
  String,
  Number,
  Integer,
  Boolean,
  Null,
  Undefined,
  Text,
  Constant,
  Flag,
  Array,
  Fixed,
  Tuple,
  Object,
  Map,
  Union,
  Enum,
  Any,
};

struct Field {
  std::string name;
  uint32_t type = 0;
};

struct Schema {
  SchemaKind kind = SchemaKind::None;
  std::string name;
  std::string text;
  double number = 0;
  int64_t lower = 0;
  uint64_t upper = 0;
  std::vector<uint32_t> parts;
  std::vector<Field> fields;
};

std::vector<Schema> schemas;

void loadSchemas(std::string_view text) {
  static const std::unordered_map<std::string_view, SchemaKind> kinds = {
      {"string", SchemaKind::String},       {"number", SchemaKind::Number},     {"integer", SchemaKind::Integer},
      {"boolean", SchemaKind::Boolean},     {"null", SchemaKind::Null},         {"undefined", SchemaKind::Undefined},
      {"text", SchemaKind::Text},           {"constant", SchemaKind::Constant}, {"flag", SchemaKind::Flag},
      {"array", SchemaKind::Array},         {"fixed", SchemaKind::Fixed},       {"tuple", SchemaKind::Tuple},
      {"object", SchemaKind::Object},       {"map", SchemaKind::Map},           {"union", SchemaKind::Union},
      {"enum", SchemaKind::Enum},           {"any", SchemaKind::Any},
  };
  Document document;
  document.text = text;
  DocumentParser(document).run();
  uint32_t definition = 1;
  for (uint32_t index = 0; index < document.nodes[0].count; index++) {
    Schema schema;
    uint32_t end = document.nodes[definition].next;
    if (document.nodes[definition].count > 0) {
      uint32_t node = definition + 1;
      schema.kind = kinds.at(rawText(document, document.nodes[node]));
      node++;
      schema.name = readText(document, document.nodes[node]);
      node++;
      while (node < end) {
        const Node &value = document.nodes[node];
        if (schema.kind == SchemaKind::Object) {
          Field field;
          field.name = readText(document, value);
          node++;
          readWhole(document, document.nodes[node], field.type);
          schema.fields.push_back(std::move(field));
        } else if (schema.kind == SchemaKind::Text) {
          schema.text = readText(document, value);
        } else if (schema.kind == SchemaKind::Constant || schema.kind == SchemaKind::Flag) {
          schema.number = readDouble(document, value);
        } else if (schema.kind == SchemaKind::Integer) {
          readWhole(document, value, schema.lower);
          node++;
          readWhole(document, document.nodes[node], schema.upper);
        } else {
          uint32_t part = 0;
          readWhole(document, value, part);
          schema.parts.push_back(part);
        }
        node++;
      }
    }
    schemas.push_back(std::move(schema));
    definition = end;
  }
}

const char *describeNode(NodeKind kind) {
  switch (kind) {
  case NodeKind::Null:
    return "null";
  case NodeKind::True:
  case NodeKind::False:
    return "a boolean";
  case NodeKind::Number:
    return "a number";
  case NodeKind::String:
    return "a string";
  case NodeKind::Array:
    return "an array";
  case NodeKind::Object:
    return "an object";
  }
  return "";
}

class Matcher {
public:
  explicit Matcher(Document &document) : document(document) {}

  bool run(uint32_t type) {
    if (match(0, schemas[type])) {
      return true;
    }
    problem = "the JSON does not fit: ";
    if (!path.empty()) {
      problem += path + " ";
    } else {
      problem += "it ";
    }
    problem += message;
    return false;
  }

private:
  Document &document;
  std::string path;
  std::string message;

  bool fail(const Schema &schema, const Node &node) {
    path.clear();
    message = "should be " + describe(schema) + " but is " + describeNode(node.kind);
    if (node.kind == NodeKind::Number || node.kind == NodeKind::String) {
      std::string_view raw = rawText(document, node);
      if (raw.size() <= 40 && node.kind == NodeKind::String) {
        message = "should be " + describe(schema) + " but is \"" + std::string(raw) + "\"";
      } else if (raw.size() <= 40) {
        message = "should be " + describe(schema) + " but is " + std::string(raw);
      }
    }
    return false;
  }

  static std::string describe(const Schema &schema) {
    switch (schema.kind) {
    case SchemaKind::String:
      return "a string";
    case SchemaKind::Number:
      return "a number";
    case SchemaKind::Boolean:
      return "a boolean";
    case SchemaKind::Null:
      return "null";
    case SchemaKind::Array:
      return "an array";
    case SchemaKind::Fixed:
      return "an array of " + std::to_string(schema.parts[1]) + " values";
    case SchemaKind::Tuple:
      return "an array of " + std::to_string(schema.parts.size()) + " values";
    case SchemaKind::Object:
    case SchemaKind::Map:
      return "an object";
    default:
      return schema.name;
    }
  }

  bool failInside(const std::string &step) {
    if (!path.empty() && path[0] != '[') {
      path = step + "." + path;
    } else {
      path = step + path;
    }
    return false;
  }

  static bool acceptsMissing(const Schema &schema) {
    if (schema.kind == SchemaKind::Undefined) {
      return true;
    }
    return schema.kind == SchemaKind::Union &&
           std::any_of(schema.parts.begin(), schema.parts.end(),
                       [](uint32_t part) { return schemas[part].kind == SchemaKind::Undefined; });
  }

  bool matchSimple(const Node &node, const Schema &schema) {
    switch (schema.kind) {
    case SchemaKind::String:
      return node.kind == NodeKind::String;
    case SchemaKind::Number:
      return node.kind == NodeKind::Number;
    case SchemaKind::Integer: {
      if (node.kind != NodeKind::Number) {
        return false;
      }
      if (schema.lower < 0) {
        int64_t value = 0;
        return readWhole(document, node, value) && value >= schema.lower && value <= static_cast<int64_t>(schema.upper);
      }
      uint64_t value = 0;
      return readWhole(document, node, value) && value <= schema.upper;
    }
    case SchemaKind::Boolean:
      return node.kind == NodeKind::True || node.kind == NodeKind::False;
    case SchemaKind::Null:
      return node.kind == NodeKind::Null;
    case SchemaKind::Text:
      return node.kind == NodeKind::String && hasText(document, node, schema.text);
    case SchemaKind::Constant:
      return node.kind == NodeKind::Number && readDouble(document, node) == schema.number;
    case SchemaKind::Flag:
      return (node.kind == NodeKind::True && schema.number == 1) || (node.kind == NodeKind::False && schema.number == 0);
    case SchemaKind::Array:
    case SchemaKind::Fixed:
    case SchemaKind::Tuple:
      return node.kind == NodeKind::Array;
    case SchemaKind::Object:
    case SchemaKind::Map:
      return node.kind == NodeKind::Object;
    case SchemaKind::Any:
      return true;
    default:
      return false;
    }
  }

  static bool isLiteral(const Schema &schema) {
    return schema.kind == SchemaKind::Text || schema.kind == SchemaKind::Constant || schema.kind == SchemaKind::Flag;
  }

  bool mightMatch(uint32_t index, const Schema &schema) {
    const Node &node = document.nodes[index];
    if (schema.kind == SchemaKind::Enum) {
      return std::any_of(schema.parts.begin(), schema.parts.end(),
                         [&](uint32_t part) { return matchSimple(node, schemas[part]); });
    }
    if (!matchSimple(node, schema)) {
      return false;
    }
    if (schema.kind != SchemaKind::Object) {
      return true;
    }
    for (const Field &field : schema.fields) {
      if (!isLiteral(schemas[field.type])) {
        continue;
      }
      int32_t found = findMember(index, field.name);
      if (found < 0 || !matchSimple(document.nodes[static_cast<uint32_t>(found)], schemas[field.type])) {
        return false;
      }
    }
    return true;
  }

  int32_t findMember(uint32_t index, std::string_view name) const {
    int32_t found = -1;
    uint32_t member = index + 1;
    for (uint32_t count = 0; count < document.nodes[index].count; count++) {
      if (hasText(document, document.nodes[member], name)) {
        found = static_cast<int32_t>(member + 1);
      }
      member = document.nodes[member + 1].next;
    }
    return found;
  }

  void skipRepeated(uint32_t index) {
    std::unordered_map<std::string, uint32_t> known;
    uint32_t member = index + 1;
    for (uint32_t count = 0; count < document.nodes[index].count; count++) {
      Node &name = document.nodes[member];
      name.isSkipped = false;
      auto [entry, isNew] = known.try_emplace(readText(document, name), member);
      if (!isNew) {
        document.nodes[entry->second].isSkipped = true;
        entry->second = member;
      }
      member = document.nodes[member + 1].next;
    }
  }

  bool matchObject(uint32_t index, const Schema &schema) {
    auto slots = static_cast<uint32_t>(document.slots.size());
    size_t width = schema.fields.size();
    document.slots.resize(slots + width, -1);
    document.nodes[index].slots = slots;
    uint32_t member = index + 1;
    size_t expected = 0;
    for (uint32_t count = 0; count < document.nodes[index].count; count++) {
      const Node &name = document.nodes[member];
      for (size_t step = 0; step < width; step++) {
        size_t field = (expected + step) % width;
        if (hasText(document, name, schema.fields[field].name)) {
          document.slots[slots + field] = static_cast<int32_t>(member + 1);
          expected = field + 1;
          break;
        }
      }
      member = document.nodes[member + 1].next;
    }
    for (size_t field = 0; field < width; field++) {
      const Schema &wanted = schemas[schema.fields[field].type];
      int32_t found = document.slots[slots + field];
      if (found < 0 && acceptsMissing(wanted)) {
        continue;
      }
      if (found < 0) {
        path.clear();
        message = "is missing";
        return failInside(schema.fields[field].name);
      }
      if (!match(static_cast<uint32_t>(found), wanted)) {
        return failInside(schema.fields[field].name);
      }
    }
    return true;
  }

  bool matchElements(uint32_t index, const Schema &schema) {
    uint32_t count = document.nodes[index].count;
    bool isTuple = schema.kind == SchemaKind::Tuple;
    if ((isTuple && count != schema.parts.size()) || (schema.kind == SchemaKind::Fixed && count != schema.parts[1])) {
      path.clear();
      message = "should be " + describe(schema) + " but has " + std::to_string(count);
      return false;
    }
    uint32_t child = index + 1;
    for (uint32_t position = 0; position < count; position++) {
      uint32_t type = schema.parts[0];
      if (isTuple) {
        type = schema.parts[position];
      }
      if (!match(child, schemas[type])) {
        return failInside("[" + std::to_string(position) + "]");
      }
      child = document.nodes[child].next;
    }
    return true;
  }

  bool matchMembers(uint32_t index, const Schema &schema) {
    skipRepeated(index);
    uint32_t member = index + 1;
    for (uint32_t count = 0; count < document.nodes[index].count; count++) {
      if (!document.nodes[member].isSkipped && !match(member + 1, schemas[schema.parts[0]])) {
        return failInside(readText(document, document.nodes[member]));
      }
      member = document.nodes[member + 1].next;
    }
    return true;
  }

  bool matchChoice(uint32_t index, const Schema &schema) {
    uint32_t candidates = 0;
    for (uint32_t choice = 0; choice < schema.parts.size(); choice++) {
      const Schema &option = schemas[schema.parts[choice]];
      if (!mightMatch(index, option)) {
        continue;
      }
      candidates++;
      if (match(index, option)) {
        document.nodes[index].choice = choice;
        return true;
      }
    }
    if (candidates == 1) {
      return false;
    }
    return fail(schema, document.nodes[index]);
  }

  bool match(uint32_t index, const Schema &schema) {
    if (schema.kind == SchemaKind::Union) {
      return matchChoice(index, schema);
    }
    if (schema.kind == SchemaKind::Enum) {
      for (uint32_t choice = 0; choice < schema.parts.size(); choice++) {
        if (matchSimple(document.nodes[index], schemas[schema.parts[choice]])) {
          document.nodes[index].slots = choice;
          return true;
        }
      }
      return fail(schema, document.nodes[index]);
    }
    if (!matchSimple(document.nodes[index], schema)) {
      return fail(schema, document.nodes[index]);
    }
    switch (schema.kind) {
    case SchemaKind::Object:
      return matchObject(index, schema);
    case SchemaKind::Array:
    case SchemaKind::Fixed:
    case SchemaKind::Tuple:
      return matchElements(index, schema);
    case SchemaKind::Map:
      return matchMembers(index, schema);
    case SchemaKind::Any:
      for (uint32_t inner = index; inner < document.nodes[index].next; inner++) {
        if (document.nodes[inner].kind == NodeKind::Object) {
          skipRepeated(inner);
        }
      }
      return true;
    default:
      return true;
    }
  }
};

Document &documentOf(uint64_t handle) {
  return *reinterpret_cast<Document *>(static_cast<uintptr_t>(handle));
}

const Node &nodeOf(uint64_t handle, int32_t node) {
  return documentOf(handle).nodes[static_cast<size_t>(node)];
}

struct JsonWriter {
  std::string output;
  std::string indent;
  std::string separator = ":";
  std::vector<bool> filled;
  bool followsName = false;

  void startLine() {
    if (!indent.empty()) {
      output += '\n';
      for (size_t depth = 0; depth < filled.size(); depth++) {
        output += indent;
      }
    }
  }

  void startValue() {
    if (followsName) {
      followsName = false;
      return;
    }
    if (filled.empty()) {
      return;
    }
    if (filled.back()) {
      output += ',';
    }
    filled.back() = true;
    startLine();
  }

  void putText(std::string_view text) {
    output += '"';
    size_t start = 0;
    for (size_t index = 0; index < text.size(); index++) {
      auto character = static_cast<unsigned char>(text[index]);
      if (character >= 32 && character != '"' && character != '\\') {
        continue;
      }
      output += text.substr(start, index - start);
      start = index + 1;
      static const std::string_view letters = "\b\f\n\r\t\"\\";
      static const std::string_view escapes = "bfnrt\"\\";
      size_t known = letters.find(static_cast<char>(character));
      if (known != std::string_view::npos) {
        output += '\\';
        output += escapes[known];
      } else {
        char buffer[8];
        std::snprintf(buffer, sizeof(buffer), "\\u%04x", character);
        output += buffer;
      }
    }
    output += text.substr(start);
    output += '"';
  }
};

JsonWriter &writerOf(uint64_t handle) {
  return *reinterpret_cast<JsonWriter *>(static_cast<uintptr_t>(handle));
}

}

extern "C" {

[[noreturn]] void trust_panic_with(const char *message, int64_t length);

uint64_t trust_open_document(const char *text, int64_t length, const char *schema, int64_t schemaLength, int32_t type) {
  {
    static std::mutex guard;
    std::lock_guard<std::mutex> lock(guard);
    if (schemas.empty()) {
      loadSchemas({schema, static_cast<size_t>(schemaLength)});
    }
  }
  auto document = std::make_unique<Document>();
  document->text = {text, static_cast<size_t>(length)};
  if (!DocumentParser(*document).run() || !Matcher(*document).run(static_cast<uint32_t>(type))) {
    return 0;
  }
  return reinterpret_cast<uintptr_t>(document.release());
}

void trust_close_document(uint64_t handle) {
  delete &documentOf(handle);
}

Text trust_find_json_problem() {
  return copyText(problem);
}

int32_t trust_node_kind(uint64_t handle, int32_t node) {
  return static_cast<int32_t>(nodeOf(handle, node).kind);
}

int32_t trust_node_count(uint64_t handle, int32_t node) {
  return static_cast<int32_t>(nodeOf(handle, node).count);
}

int32_t trust_next_node(uint64_t handle, int32_t node) {
  return static_cast<int32_t>(nodeOf(handle, node).next);
}

int32_t trust_is_skipped(uint64_t handle, int32_t node) {
  return nodeOf(handle, node).isSkipped;
}

int32_t trust_choice_of(uint64_t handle, int32_t node) {
  return static_cast<int32_t>(nodeOf(handle, node).choice);
}

int32_t trust_entry_of(uint64_t handle, int32_t node) {
  return static_cast<int32_t>(nodeOf(handle, node).slots);
}

int32_t trust_member_at(uint64_t handle, int32_t node, int32_t field) {
  return documentOf(handle).slots[nodeOf(handle, node).slots + static_cast<size_t>(field)];
}

Text trust_read_text(uint64_t handle, int32_t node) {
  const Node &found = nodeOf(handle, node);
  if (!found.hasEscapes) {
    return copyText(rawText(documentOf(handle), found));
  }
  return copyText(readText(documentOf(handle), found));
}

double trust_read_number(uint64_t handle, int32_t node) {
  return readDouble(documentOf(handle), nodeOf(handle, node));
}

int64_t trust_read_integer(uint64_t handle, int32_t node) {
  int64_t value = 0;
  readWhole(documentOf(handle), nodeOf(handle, node), value);
  return value;
}

uint64_t trust_read_unsigned(uint64_t handle, int32_t node) {
  uint64_t value = 0;
  readWhole(documentOf(handle), nodeOf(handle, node), value);
  return value;
}

int32_t trust_read_boolean(uint64_t handle, int32_t node) {
  return nodeOf(handle, node).kind == NodeKind::True;
}

uint64_t trust_open_json(double width, const char *indent, int64_t length) {
  auto *writer = new JsonWriter();
  writer->indent.assign(indent, static_cast<size_t>(std::min<int64_t>(length, 10)));
  if (width >= 1) {
    writer->indent.assign(static_cast<size_t>(std::min(width, 10.0)), ' ');
  }
  if (!writer->indent.empty()) {
    writer->separator = ": ";
  }
  return reinterpret_cast<uintptr_t>(writer);
}

Text trust_close_json(uint64_t handle) {
  JsonWriter &writer = writerOf(handle);
  Text result = copyText(writer.output);
  delete &writer;
  return result;
}

void trust_open_list(uint64_t handle, int32_t isObject) {
  JsonWriter &writer = writerOf(handle);
  writer.startValue();
  if (writer.filled.size() >= static_cast<size_t>(maximumDepth)) {
    std::string_view message = "this value is nested too deeply for JSON, or it contains itself";
    trust_panic_with(message.data(), static_cast<int64_t>(message.size()));
  }
  if (isObject != 0) {
    writer.output += '{';
  } else {
    writer.output += '[';
  }
  writer.filled.push_back(false);
}

void trust_close_list(uint64_t handle, int32_t isObject) {
  JsonWriter &writer = writerOf(handle);
  bool isFilled = writer.filled.back();
  writer.filled.pop_back();
  if (isFilled) {
    writer.startLine();
  }
  if (isObject != 0) {
    writer.output += '}';
  } else {
    writer.output += ']';
  }
}

void trust_put_name(uint64_t handle, const char *name, int64_t length) {
  JsonWriter &writer = writerOf(handle);
  writer.startValue();
  writer.putText({name, static_cast<size_t>(length)});
  writer.output += writer.separator;
  writer.followsName = true;
}

void trust_put_text(uint64_t handle, const char *text, int64_t length) {
  JsonWriter &writer = writerOf(handle);
  writer.startValue();
  writer.putText({text, static_cast<size_t>(length)});
}

void trust_put_number(uint64_t handle, double value) {
  JsonWriter &writer = writerOf(handle);
  writer.startValue();
  if (std::isfinite(value)) {
    writer.output += formatNumber(value);
  } else {
    writer.output += "null";
  }
}

void trust_put_integer(uint64_t handle, int64_t value) {
  JsonWriter &writer = writerOf(handle);
  writer.startValue();
  writer.output += std::to_string(value);
}

void trust_put_unsigned(uint64_t handle, uint64_t value) {
  JsonWriter &writer = writerOf(handle);
  writer.startValue();
  writer.output += std::to_string(value);
}

void trust_put_boolean(uint64_t handle, int32_t value) {
  JsonWriter &writer = writerOf(handle);
  writer.startValue();
  if (value != 0) {
    writer.output += "true";
  } else {
    writer.output += "false";
  }
}

void trust_put_null(uint64_t handle) {
  JsonWriter &writer = writerOf(handle);
  writer.startValue();
  writer.output += "null";
}

}
