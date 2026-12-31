#include "header.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace trust {

namespace {

const std::set<std::string> reservedNames = {
    "alignas", "alignof", "and", "asm", "auto", "bool", "break", "case", "catch", "char", "class", "const",
    "continue", "default", "delete", "do", "double", "else", "enum", "explicit", "export", "extern", "false",
    "float", "for", "friend", "goto", "if", "inline", "int", "long", "namespace", "new", "not", "nullptr",
    "operator", "or", "private", "protected", "public", "register", "restrict", "return", "short", "signed",
    "sizeof", "static", "struct", "switch", "template", "this", "throw", "true", "try", "typedef", "typename",
    "union", "unsigned", "using", "virtual", "void", "volatile", "while", "xor",
};

void collectStructs(Type type, std::set<std::string> &names) {
  type = withoutNullish(type);
  while (type.kind == TypeKind::Pointer || type.kind == TypeKind::FixedArray) {
    type = *type.element;
  }
  if (isStruct(type)) {
    names.insert(type.shape->name);
  }
}

std::string typeInC(Type type, bool isParameter) {
  type = withoutNullish(type);
  if (type == Type::Void) {
    return "void";
  }
  if (type == Type::Boolean) {
    return "bool";
  }
  if (type == Type::Number) {
    return "double";
  }
  if (type == Type::Float32) {
    return "float";
  }
  if (type.kind == TypeKind::Enum) {
    return "int32_t";
  }
  if (type.kind == TypeKind::FixedArray) {
    return typeInC(*type.element, false);
  }
  if (isStruct(type)) {
    return "struct " + type.shape->name;
  }
  if (type.kind == TypeKind::Pointer) {
    if (*type.element == Type::Unumber8 && isParameter) {
      return "const char *";
    }
    if (*type.element == Type::Unumber8) {
      return "char *";
    }
    std::string element = typeInC(*type.element, false);
    if (element.back() != '*') {
      element += " ";
    }
    return element + "*";
  }
  std::string name = "int";
  if (!isSigned(type)) {
    name = "uint";
  }
  return name + std::to_string(bitWidth(type)) + "_t";
}

std::string joinName(const std::string &type, const std::string &name) {
  if (type.back() == '*' || name.empty()) {
    return type + name;
  }
  return type + " " + name;
}

std::string nameInC(const std::string &name) {
  bool isPlain = !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char character) {
    return character < 128 && (std::isalnum(character) || character == '_');
  });
  if (!isPlain) {
    return "";
  }
  if (reservedNames.contains(name)) {
    return name + "_";
  }
  return name;
}

}

std::string writeHeader(const Program &program, const std::string &name) {
  std::string guard = "TRUST_";
  for (unsigned char character : name) {
    if (std::isalnum(character)) {
      guard += static_cast<char>(std::toupper(character));
    } else {
      guard += '_';
    }
  }
  guard += "_H";
  std::set<std::string> structs;
  std::string functions;
  for (const auto &[exported, function] : program.foreignExports) {
    std::string parameters;
    for (const Parameter &parameter : function->parameters) {
      if (!parameters.empty()) {
        parameters += ", ";
      }
      collectStructs(parameter.type, structs);
      parameters += joinName(typeInC(parameter.type, true), nameInC(parameter.name));
    }
    if (parameters.empty()) {
      parameters = "void";
    }
    collectStructs(*function->returnType, structs);
    functions += joinName(typeInC(*function->returnType, false), exported) + "(" + parameters + ");\n";
  }
  std::string declarations;
  for (const std::string &declared : structs) {
    declarations += "struct " + declared + ";\n";
  }
  if (!declarations.empty()) {
    declarations += "\n";
  }
  return "#ifndef " + guard + "\n#define " + guard +
         "\n\n#include <stdbool.h>\n#include <stdint.h>\n\n#ifdef __cplusplus\nextern \"C\" {\n#endif\n\n" +
         declarations + functions + "\n#ifdef __cplusplus\n}\n#endif\n\n#endif\n";
}

}
