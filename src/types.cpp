#include "types.hpp"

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

}

Type sequenceOf(TypeKind kind, Type element, uint64_t length) {
  return {kind, intern(element), length};
}

std::string typeName(Type type) {
  if (type.kind == TypeKind::Array) {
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
  if (type.kind == TypeKind::String || type.kind == TypeKind::Slice) {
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
