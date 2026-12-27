#include "types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace trust {

namespace {

const std::array<std::pair<Type, const char *>, 14> typeNames = {{
    {Type::Void, "void"},
    {Type::Boolean, "boolean"},
    {Type::String, "string"},
    {Type::Number, "number"},
    {Type::Float32, "float32"},
    {Type::Number8, "number8"},
    {Type::Number16, "number16"},
    {Type::Number32, "number32"},
    {Type::Number64, "number64"},
    {Type::Unumber8, "unumber8"},
    {Type::Unumber16, "unumber16"},
    {Type::Unumber32, "unumber32"},
    {Type::Unumber64, "unumber64"},
    {Type::Allocator, "Allocator"},
}};

const Type *intern(Type type) {
  static std::vector<std::unique_ptr<Type>> known;
  for (const std::unique_ptr<Type> &candidate : known) {
    if (*candidate == type) {
      return candidate.get();
    }
  }
  known.push_back(std::make_unique<Type>(type));
  return known.back().get();
}

std::vector<std::unique_ptr<Shape>> &shapes() {
  static std::vector<std::unique_ptr<Shape>> known;
  return known;
}

bool isSameShape(const Shape *left, const Shape *right) {
  if (left == right) {
    return true;
  }
  if (left->declaration != nullptr || right->declaration != nullptr || !left->isComplete || !right->isComplete ||
      left->members.size() != right->members.size()) {
    return false;
  }
  static std::vector<std::pair<const Shape *, const Shape *>> assumed;
  std::pair<const Shape *, const Shape *> pair = {left, right};
  if (std::find(assumed.begin(), assumed.end(), pair) != assumed.end()) {
    return true;
  }
  assumed.push_back(pair);
  bool isSame = true;
  for (size_t index = 0; index < left->members.size() && isSame; index++) {
    const Member &first = left->members[index];
    const Member &second = right->members[index];
    isSame = first.name == second.name && first.kind == second.kind && first.type == second.type;
  }
  assumed.pop_back();
  return isSame;
}

bool isSameSignature(const Signature *left, const Signature *right) {
  return left == right || (left->result == right->result && left->parameters == right->parameters);
}

std::string signatureName(const Signature &signature) {
  std::string text = "(";
  for (size_t index = 0; index < signature.parameters.size(); index++) {
    if (index > 0) {
      text += ", ";
    }
    text += typeName(signature.parameters[index]);
  }
  return text + ") => " + typeName(signature.result);
}

std::string shapeName(const Shape &shape) {
  if (!shape.name.empty()) {
    return shape.name;
  }
  if (shape.members.empty()) {
    return "{}";
  }
  std::string text = "{ ";
  for (size_t index = 0; index < shape.members.size(); index++) {
    if (index > 0) {
      text += ", ";
    }
    text += shape.members[index].name + ": " + typeName(shape.members[index].type);
  }
  return text + " }";
}

}

bool Type::operator==(const Type &other) const {
  if (kind != other.kind || length != other.length) {
    return false;
  }
  if (kind == TypeKind::Object) {
    return isSameShape(shape, other.shape);
  }
  if (kind == TypeKind::Function) {
    return isSameSignature(signature, other.signature);
  }
  if (kind == TypeKind::Enum) {
    return enumeration == other.enumeration;
  }
  if (element == nullptr || element == other.element) {
    return element == other.element;
  }
  return other.element != nullptr && *element == *other.element;
}

Type functionOf(std::vector<Type> parameters, Type result) {
  static std::vector<std::unique_ptr<Signature>> known;
  known.push_back(std::make_unique<Signature>(Signature{std::move(parameters), result}));
  Type type;
  type.kind = TypeKind::Function;
  type.signature = known.back().get();
  return type;
}

Type objectOf(Shape *shape) {
  Type type;
  type.kind = TypeKind::Object;
  type.shape = shape;
  return type;
}

Shape *createShape(const std::string &name) {
  shapes().push_back(std::make_unique<Shape>());
  shapes().back()->name = name;
  return shapes().back().get();
}

const std::vector<std::unique_ptr<Shape>> &allShapes() {
  return shapes();
}

void completeShape(Shape &shape) {
  std::sort(shape.members.begin(), shape.members.end(),
            [](const Member &left, const Member &right) { return left.name < right.name; });
  shape.isComplete = true;
}

const Member *findMember(const Shape &shape, const std::string &name) {
  for (const Member &member : shape.members) {
    if (member.name == name) {
      return &member;
    }
  }
  return nullptr;
}

Type sequenceOf(TypeKind kind, Type element, uint64_t length) {
  Type type;
  type.kind = kind;
  type.element = intern(element);
  type.length = length;
  return type;
}

std::string typeName(Type type) {
  if (type.kind == TypeKind::Object) {
    return shapeName(*type.shape);
  }
  if (type.kind == TypeKind::Function) {
    return signatureName(*type.signature);
  }
  if (type.kind == TypeKind::Enum) {
    return type.enumeration->name;
  }
  if (type.kind == TypeKind::Array) {
    if (type.element->kind == TypeKind::Function) {
      return "(" + typeName(*type.element) + ")[]";
    }
    return typeName(*type.element) + "[]";
  }
  if (type.kind == TypeKind::Slice) {
    return "Slice<" + typeName(*type.element) + ">";
  }
  if (type.kind == TypeKind::FixedArray) {
    return "FixedArray<" + typeName(*type.element) + ", " + std::to_string(type.length) + ">";
  }
  for (const auto &[candidate, name] : typeNames) {
    if (candidate == type) {
      return name;
    }
  }
  return "unknown";
}

std::optional<Type> typeFromName(const std::string &name) {
  for (const auto &[type, candidate] : typeNames) {
    if (name == candidate) {
      return type;
    }
  }
  return std::nullopt;
}

bool isSigned(Type type) {
  return type == Type::Number8 || type == Type::Number16 || type == Type::Number32 || type == Type::Number64;
}

bool isInteger(Type type) {
  return isSigned(type) || type == Type::Unumber8 || type == Type::Unumber16 || type == Type::Unumber32 ||
         type == Type::Unumber64;
}

bool isNumeric(Type type) {
  return isInteger(type) || type == Type::Number || type == Type::Float32;
}

bool isSequence(Type type) {
  return type.kind == TypeKind::Array || type.kind == TypeKind::Slice || type.kind == TypeKind::FixedArray;
}

uint64_t storageSize(Type type) {
  if (type.kind == TypeKind::FixedArray) {
    return storageSize(*type.element) * type.length;
  }
  if (type.kind == TypeKind::String || type.kind == TypeKind::Slice || type.kind == TypeKind::Object ||
      type.kind == TypeKind::Function || type.kind == TypeKind::Enum) {
    return 16;
  }
  if (type.kind == TypeKind::Array || type.kind == TypeKind::Allocator) {
    return 8;
  }
  return static_cast<uint64_t>(bitWidth(type) + 7) / 8;
}

int bitWidth(Type type) {
  switch (type.kind) {
  case TypeKind::Void:
  case TypeKind::String:
  case TypeKind::Array:
  case TypeKind::Slice:
  case TypeKind::FixedArray:
  case TypeKind::Allocator:
  case TypeKind::Object:
  case TypeKind::Function:
  case TypeKind::Enum:
    return 0;
  case TypeKind::Boolean:
    return 1;
  case TypeKind::Number8:
  case TypeKind::Unumber8:
    return 8;
  case TypeKind::Number16:
  case TypeKind::Unumber16:
    return 16;
  case TypeKind::Float32:
  case TypeKind::Number32:
  case TypeKind::Unumber32:
    return 32;
  case TypeKind::Number:
  case TypeKind::Number64:
  case TypeKind::Unumber64:
    return 64;
  }
  return 0;
}

bool widensTo(Type from, Type to) {
  if (from == to) {
    return true;
  }
  if (from == Type::Float32) {
    return to == Type::Number;
  }
  if (!isInteger(from)) {
    return false;
  }
  if (to == Type::Number) {
    return bitWidth(from) <= 32;
  }
  if (to == Type::Float32) {
    return bitWidth(from) <= 16;
  }
  if (!isInteger(to) || bitWidth(from) >= bitWidth(to)) {
    return false;
  }
  return isSigned(to) || !isSigned(from);
}

bool constantFits(const NumericConstant &constant, Type type) {
  if (type == Type::Number || type == Type::Float32) {
    return true;
  }
  if (!isInteger(type) || !constant.isInteger) {
    return false;
  }
  __int128 one = 1;
  __int128 lower = 0;
  __int128 upper = (one << bitWidth(type)) - 1;
  if (isSigned(type)) {
    lower = -(one << (bitWidth(type) - 1));
    upper = (one << (bitWidth(type) - 1)) - 1;
  }
  return constant.integer >= lower && constant.integer <= upper;
}

NumericConstant constantFromDouble(double value) {
  NumericConstant constant;
  constant.value = value;
  if (std::isfinite(value) && std::trunc(value) == value && std::fabs(value) < 0x1p100) {
    constant.isInteger = true;
    constant.integer = static_cast<__int128>(value);
  }
  return constant;
}

}
