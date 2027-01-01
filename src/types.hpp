#pragma once

#include "diagnostics.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mero {

enum class TypeKind {
  Void,
  Boolean,
  String,
  Number,
  Float32,
  Number8,
  Number16,
  Number32,
  Number64,
  Unumber8,
  Unumber16,
  Unumber32,
  Unumber64,
  Array,
  Slice,
  FixedArray,
  Allocator,
  Object,
  Function,
  Enum,
  Null,
  Undefined,
  Never,
  Literal,
  Union,
  Tuple,
  Pointer,
};

struct Shape;
struct Signature;
struct Enumeration;
struct Literal;
struct Alternatives;
struct ClassStatement;
struct FunctionStatement;

struct Type {
  TypeKind kind = TypeKind::Void;
  const Type *element = nullptr;
  uint64_t length = 0;
  bool isReadonly = false;
  bool isStep = false;

  Shape *shape = nullptr;
  const Signature *signature = nullptr;
  const Enumeration *enumeration = nullptr;
  const Literal *literal = nullptr;
  const Alternatives *alternatives = nullptr;

  bool operator==(const Type &other) const;

  static const Type Void;
  static const Type Boolean;
  static const Type String;
  static const Type Number;
  static const Type Float32;
  static const Type Number8;
  static const Type Number16;
  static const Type Number32;
  static const Type Number64;
  static const Type Unumber8;
  static const Type Unumber16;
  static const Type Unumber32;
  static const Type Unumber64;
  static const Type Allocator;
  static const Type Null;
  static const Type Undefined;
  static const Type Never;
};

inline constexpr Type Type::Void{TypeKind::Void};
inline constexpr Type Type::Boolean{TypeKind::Boolean};
inline constexpr Type Type::String{TypeKind::String};
inline constexpr Type Type::Number{TypeKind::Number};
inline constexpr Type Type::Float32{TypeKind::Float32};
inline constexpr Type Type::Number8{TypeKind::Number8};
inline constexpr Type Type::Number16{TypeKind::Number16};
inline constexpr Type Type::Number32{TypeKind::Number32};
inline constexpr Type Type::Number64{TypeKind::Number64};
inline constexpr Type Type::Unumber8{TypeKind::Unumber8};
inline constexpr Type Type::Unumber16{TypeKind::Unumber16};
inline constexpr Type Type::Unumber32{TypeKind::Unumber32};
inline constexpr Type Type::Unumber64{TypeKind::Unumber64};
inline constexpr Type Type::Allocator{TypeKind::Allocator};
inline constexpr Type Type::Null{TypeKind::Null};
inline constexpr Type Type::Undefined{TypeKind::Undefined};
inline constexpr Type Type::Never{TypeKind::Never};

struct Literal {
  Type base;
  std::string text;
  double number = 0;
  bool isTrue = false;
};

struct Alternatives {
  std::vector<Type> members;
};

struct Signature {
  std::vector<Type> parameters;
  Type result;
};

struct Enumeration {
  std::string name;
  bool isText = false;
  int64_t lower = 0;
  int64_t upper = 0;
};

enum class MemberKind {
  Field,
  Method,
  Accessor,
};

enum class Access {
  Public,
  Protected,
  Private,
};

struct Member {
  std::string name;
  Type type;
  MemberKind kind = MemberKind::Field;
  bool isReadonly = false;
  bool isOptional = false;
  Access access = Access::Public;
  const ClassStatement *owner = nullptr;
  FunctionStatement *method = nullptr;
  FunctionStatement *setter = nullptr;
  size_t position = 0;
  Span span;
};

struct Shape {
  std::string name;
  const void *origin = nullptr;
  std::vector<Type> arguments;
  std::vector<Member> members;
  ClassStatement *declaration = nullptr;
  bool isComplete = false;
  bool isDynamic = false;
  bool isForeign = false;
  Shape *canonical = nullptr;
  std::vector<Shape *> upcasts;
};

inline constexpr int64_t maximumLength = (int64_t(1) << 30) - 1;

struct NumericConstant {
  double value = 0;
  bool isInteger = false;
  __int128 integer = 0;
};

Type sequenceOf(TypeKind kind, Type element, uint64_t length = 0);
Type readonlyOf(Type type);
Type tupleOf(std::vector<Type> elements);
Type stepOf(Type value, Type result);
Type functionOf(std::vector<Type> parameters, Type result);
Type objectOf(Shape *shape);
Type textLiteral(const std::string &text);
Type numberLiteral(double number);
Type booleanLiteral(bool isTrue);
Type unionOf(const std::vector<Type> &types);
std::vector<Type> alternativesOf(Type type);
bool hasAlternative(Type type, Type candidate);
Type widenLiteral(Type type);
bool isNullish(Type type);
bool hasNullish(Type type);
Type withoutNullish(Type type);
std::optional<Type> literalBase(Type type);
std::string typeOfName(Type type);
Shape *createShape(const std::string &name);
const std::vector<std::unique_ptr<Shape>> &allShapes();
void resetTypes();
void completeShape(Shape &shape);
std::vector<Member> declaredMembers(const Shape &shape);
const Member *findMember(const Shape &shape, const std::string &name);
std::string typeName(Type type);
Type underlying(Type type);
std::optional<Type> typeFromName(const std::string &name);
bool isInteger(Type type);
bool isSigned(Type type);
bool isNumeric(Type type);
bool isSequence(Type type);
bool isStruct(Type type);
bool isInline(Type type);
uint64_t storageSize(const Type &type);
int bitWidth(Type type);
bool widensTo(Type from, Type to);
bool constantFits(const NumericConstant &constant, Type type);
NumericConstant constantFromDouble(double value);

}
