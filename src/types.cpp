#include "types.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace mero {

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

struct Interned {
  std::vector<std::unique_ptr<Type>> elements;
  std::vector<std::unique_ptr<Type>> steps;
  std::vector<std::unique_ptr<Shape>> shapes;
  std::vector<std::unique_ptr<Literal>> literals;
  std::vector<std::unique_ptr<Signature>> signatures;
  std::vector<std::unique_ptr<Alternatives>> alternatives;
};

Interned interned;

const Type *intern(Type type) {
  std::vector<std::unique_ptr<Type>> &known = interned.elements;
  for (const std::unique_ptr<Type> &candidate : known) {
    if (*candidate == type) {
      return candidate.get();
    }
  }
  known.push_back(std::make_unique<Type>(type));
  return known.back().get();
}

std::vector<std::unique_ptr<Shape>> &shapes() {
  return interned.shapes;
}

bool isSameShape(const Shape *left, const Shape *right) {
  if (left == right) {
    return true;
  }
  if (left->declaration != nullptr || right->declaration != nullptr || left->isForeign || right->isForeign ||
      !left->isComplete || !right->isComplete ||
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

std::string literalName(const Literal &literal) {
  if (literal.base == Type::String) {
    return "\"" + literal.text + "\"";
  }
  if (literal.base == Type::Boolean) {
    if (literal.isTrue) {
      return "true";
    }
    return "false";
  }
  std::array<char, 32> buffer;
  std::to_chars_result result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), literal.number);
  return std::string(buffer.data(), result.ptr);
}

std::string unionName(const std::vector<Type> &members) {
  std::string text;
  for (Type member : members) {
    if (!text.empty()) {
      text += " | ";
    }
    if (member.kind == TypeKind::Function) {
      text += "(" + typeName(member) + ")";
    } else {
      text += typeName(member);
    }
  }
  return text;
}

Type createLiteral(Literal literal) {
  std::vector<std::unique_ptr<Literal>> &known = interned.literals;
  Type type;
  type.kind = TypeKind::Literal;
  for (const std::unique_ptr<Literal> &candidate : known) {
    if (candidate->base == literal.base && candidate->text == literal.text &&
        candidate->number == literal.number && candidate->isTrue == literal.isTrue) {
      type.literal = candidate.get();
      return type;
    }
  }
  known.push_back(std::make_unique<Literal>(std::move(literal)));
  type.literal = known.back().get();
  return type;
}

bool containsType(const std::vector<Type> &types, Type type) {
  return std::find(types.begin(), types.end(), type) != types.end();
}

bool isSameUnion(const std::vector<Type> &left, const std::vector<Type> &right) {
  for (Type type : left) {
    if (!containsType(right, type)) {
      return false;
    }
  }
  for (Type type : right) {
    if (!containsType(left, type)) {
      return false;
    }
  }
  return true;
}

std::string shapeName(const Shape &shape) {
  if (!shape.name.empty()) {
    if (shape.name.starts_with("Dictionary<")) {
      return "Record<string, " + shape.name.substr(11);
    }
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
  if (kind != other.kind || length != other.length || isReadonly != other.isReadonly) {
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
  if (kind == TypeKind::Literal) {
    return literal == other.literal;
  }
  if (kind == TypeKind::Tuple) {
    if (isStep != other.isStep || (isStep && *element != *other.element)) {
      return false;
    }
    return alternatives == other.alternatives || alternatives->members == other.alternatives->members;
  }
  if (kind == TypeKind::Union) {
    return alternatives == other.alternatives || isSameUnion(alternatives->members, other.alternatives->members);
  }
  if (element == nullptr || element == other.element) {
    return element == other.element;
  }
  return other.element != nullptr && *element == *other.element;
}

Type functionOf(std::vector<Type> parameters, Type result) {
  std::vector<std::unique_ptr<Signature>> &known = interned.signatures;
  while (!parameters.empty() && parameters.back() == Type::Undefined) {
    parameters.pop_back();
  }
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

Type textLiteral(const std::string &text) {
  Literal literal;
  literal.base = Type::String;
  literal.text = text;
  return createLiteral(std::move(literal));
}

Type numberLiteral(double number) {
  Literal literal;
  literal.base = Type::Number;
  literal.number = number;
  return createLiteral(std::move(literal));
}

Type booleanLiteral(bool isTrue) {
  Literal literal;
  literal.base = Type::Boolean;
  literal.isTrue = isTrue;
  return createLiteral(std::move(literal));
}

std::vector<Type> alternativesOf(Type type) {
  if (type.kind == TypeKind::Union) {
    return type.alternatives->members;
  }
  if (type == Type::Never) {
    return {};
  }
  return {type};
}

Type unionOf(const std::vector<Type> &types) {
  std::vector<Type> flat;
  for (Type type : types) {
    for (Type member : alternativesOf(type)) {
      if (!containsType(flat, member)) {
        flat.push_back(member);
      }
    }
  }
  if (containsType(flat, booleanLiteral(true)) && containsType(flat, booleanLiteral(false)) &&
      !containsType(flat, Type::Boolean)) {
    *std::find(flat.begin(), flat.end(), booleanLiteral(true)) = Type::Boolean;
  }
  std::vector<Type> members;
  for (Type member : flat) {
    if (member.kind != TypeKind::Literal || !containsType(flat, member.literal->base)) {
      members.push_back(member);
    }
  }
  if (members.empty()) {
    return Type::Never;
  }
  if (members.size() == 1) {
    return members[0];
  }
  std::vector<std::unique_ptr<Alternatives>> &known = interned.alternatives;
  known.push_back(std::make_unique<Alternatives>(Alternatives{std::move(members)}));
  Type type;
  type.kind = TypeKind::Union;
  type.alternatives = known.back().get();
  return type;
}

bool hasAlternative(Type type, Type candidate) {
  return containsType(alternativesOf(type), candidate);
}

Type widenLiteral(Type type) {
  if (type.kind == TypeKind::Literal) {
    return type.literal->base;
  }
  if (type.kind != TypeKind::Union) {
    return type;
  }
  std::vector<Type> members;
  for (Type member : type.alternatives->members) {
    members.push_back(widenLiteral(member));
  }
  return unionOf(members);
}

std::string typeOfName(Type type) {
  type = widenLiteral(type);
  if (type == Type::String || (type.kind == TypeKind::Enum && type.enumeration->isText)) {
    return "string";
  }
  if (type == Type::Boolean) {
    return "boolean";
  }
  if (type == Type::Undefined) {
    return "undefined";
  }
  if (isNumeric(type) || type.kind == TypeKind::Enum) {
    return "number";
  }
  if (type.kind == TypeKind::Function) {
    return "function";
  }
  return "object";
}

std::optional<Type> literalBase(Type type) {
  std::optional<Type> base;
  for (Type member : alternativesOf(type)) {
    if (member.kind != TypeKind::Literal || (base && *base != member.literal->base)) {
      return std::nullopt;
    }
    base = member.literal->base;
  }
  return base;
}

bool isNullish(Type type) {
  return type == Type::Null || type == Type::Undefined;
}

bool hasNullish(Type type) {
  return hasAlternative(type, Type::Null) || hasAlternative(type, Type::Undefined);
}

Type withoutNullish(Type type) {
  std::vector<Type> kept;
  for (Type member : alternativesOf(type)) {
    if (!isNullish(member)) {
      kept.push_back(member);
    }
  }
  return unionOf(kept);
}

Shape *createShape(const std::string &name) {
  shapes().push_back(std::make_unique<Shape>());
  shapes().back()->name = name;
  return shapes().back().get();
}

const std::vector<std::unique_ptr<Shape>> &allShapes() {
  return shapes();
}

void resetTypes() {
  interned = Interned();
}

std::vector<Member> declaredMembers(const Shape &shape) {
  std::vector<Member> members = shape.members;
  std::sort(members.begin(), members.end(),
            [](const Member &left, const Member &right) { return left.position < right.position; });
  return members;
}

void completeShape(Shape &shape) {
  for (size_t index = 0; index < shape.members.size(); index++) {
    shape.members[index].position = index;
  }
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

Type readonlyOf(Type type) {
  if (type.kind == TypeKind::Array) {
    type.isReadonly = true;
  }
  return type;
}

Type tupleOf(std::vector<Type> elements) {
  std::vector<std::unique_ptr<Alternatives>> &known = interned.alternatives;
  known.push_back(std::make_unique<Alternatives>(Alternatives{std::move(elements)}));
  Type type;
  type.kind = TypeKind::Tuple;
  type.alternatives = known.back().get();
  return type;
}

Type stepOf(Type value, Type result) {
  Type type = tupleOf({Type::Boolean, unionOf({value, result})});
  type.isStep = true;
  std::vector<std::unique_ptr<Type>> &known = interned.steps;
  known.push_back(std::make_unique<Type>(tupleOf({value, result})));
  type.element = known.back().get();
  return type;
}

Type underlying(Type type) {
  if (std::optional<Type> base = literalBase(type)) {
    return *base;
  }
  if (type.kind != TypeKind::Enum) {
    return type;
  }
  if (type.enumeration->isText) {
    return Type::String;
  }
  return Type::Number32;
}

std::string typeName(Type type) {
  if (type == Type::Null) {
    return "null";
  }
  if (type == Type::Undefined) {
    return "undefined";
  }
  if (type == Type::Never) {
    return "never";
  }
  if (type.kind == TypeKind::Literal) {
    return literalName(*type.literal);
  }
  if (type.kind == TypeKind::Union) {
    return unionName(type.alternatives->members);
  }
  if (type.kind == TypeKind::Object) {
    return shapeName(*type.shape);
  }
  if (type.kind == TypeKind::Function) {
    return signatureName(*type.signature);
  }
  if (type.kind == TypeKind::Enum) {
    return type.enumeration->name;
  }
  if (type.isStep) {
    const std::vector<Type> &parts = type.element->alternatives->members;
    std::string text = "IteratorResult<" + typeName(parts[0]);
    if (parts[1] != Type::Undefined) {
      text += ", " + typeName(parts[1]);
    }
    return text + ">";
  }
  if (type.kind == TypeKind::Tuple) {
    std::string text = "[";
    for (Type element : type.alternatives->members) {
      if (text.size() > 1) {
        text += ", ";
      }
      text += typeName(element);
    }
    return text + "]";
  }
  if (type.kind == TypeKind::Array && type.isReadonly) {
    type.isReadonly = false;
    return "readonly " + typeName(type);
  }
  if (type.kind == TypeKind::Array) {
    if ((type.element->kind == TypeKind::Array && type.element->isReadonly) || type.element->kind == TypeKind::Function || type.element->kind == TypeKind::Union) {
      return "(" + typeName(*type.element) + ")[]";
    }
    return typeName(*type.element) + "[]";
  }
  if (type.kind == TypeKind::Pointer) {
    return "Pointer<" + typeName(*type.element) + ">";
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

bool isStruct(Type type) {
  return type.kind == TypeKind::Object && type.shape->isForeign;
}

bool isInline(Type type) {
  return type.kind == TypeKind::FixedArray || isStruct(type);
}

uint64_t storageSize(const Type &type) {
  if (type.kind == TypeKind::Literal) {
    return storageSize(type.literal->base);
  }
  if (type.kind == TypeKind::Union) {
    uint64_t largest = 0;
    for (const Type &member : type.alternatives->members) {
      largest = std::max(largest, storageSize(member));
    }
    return (largest + 7) / 8 * 8 + 8;
  }
  if (type.kind == TypeKind::Tuple) {
    uint64_t total = 0;
    for (const Type &element : type.alternatives->members) {
      total += (storageSize(element) + 7) / 8 * 8;
    }
    return total;
  }
  if (type.kind == TypeKind::FixedArray) {
    return storageSize(*type.element) * type.length;
  }
  if (type.kind == TypeKind::String || type.kind == TypeKind::Slice || type.kind == TypeKind::Object ||
      type.kind == TypeKind::Function || type.kind == TypeKind::Enum) {
    return 16;
  }
  if (type.kind == TypeKind::Array || type.kind == TypeKind::Allocator || type.kind == TypeKind::Pointer) {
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
  case TypeKind::Null:
  case TypeKind::Undefined:
  case TypeKind::Never:
  case TypeKind::Literal:
  case TypeKind::Union:
  case TypeKind::Tuple:
  case TypeKind::Pointer:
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
  if (from.kind == TypeKind::Array && to.kind == TypeKind::Array) {
    return to.isReadonly && *from.element == *to.element;
  }
  if (from.kind == TypeKind::Tuple && to.kind == TypeKind::Tuple) {
    const std::vector<Type> &given = from.alternatives->members;
    const std::vector<Type> &wanted = to.alternatives->members;
    bool fits = given.size() == wanted.size();
    for (size_t index = 0; fits && index < given.size(); index++) {
      bool isInside = true;
      for (Type member : alternativesOf(given[index])) {
        isInside = isInside && (hasAlternative(wanted[index], member) ||
                                (member.kind == TypeKind::Literal && hasAlternative(wanted[index], member.literal->base)));
      }
      fits = isInside || widensTo(given[index], wanted[index]);
    }
    return fits;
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
