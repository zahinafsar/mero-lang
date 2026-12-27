#include "checker.hpp"

#include <algorithm>
#include <limits>
#include <unordered_map>

namespace trust {

namespace {

struct Symbol {
  Variable *variable = nullptr;
  FunctionStatement *function = nullptr;
  ClassStatement *declaration = nullptr;
  EnumStatement *enumeration = nullptr;
};

struct Scope {
  Scope *parent = nullptr;
  std::unordered_map<std::string, Symbol> symbols;
};

struct Flow {
  bool isReachable = true;
  std::set<const void *> unassigned;
};

const Flow unreachable = {false, {}};

Flow merge(const Flow &left, const Flow &right) {
  if (!left.isReachable) {
    return right;
  }
  if (!right.isReachable) {
    return left;
  }
  Flow result = left;
  result.unassigned.insert(right.unassigned.begin(), right.unassigned.end());
  return result;
}

struct JumpTarget {
  std::vector<std::string> labels;
  bool isLoop = false;
  bool needsLabel = false;
  Flow breakFlow = unreachable;
  Flow continueFlow = unreachable;
};

struct Frame {
  Scope *scope;
  FunctionStatement *function;
  std::vector<ReturnStatement *> *returns;
  std::vector<JumpTarget> jumps;
  bool insideDefer;
  Flow flow;
  Flow returnFlow;
  const Expression *superCall;
};

struct FunctionContext {
  std::vector<Type> parameters;
  std::optional<Type> result;
};

struct ClosureSite {
  FunctionStatement *function;
  FunctionStatement *user;
  size_t sequence;
  Span span;
};

struct KeptSite {
  FunctionStatement *closure;
  FunctionStatement *callee;
  size_t index;
  std::string name;
  Span span;
};

struct TopLevelCall {
  FunctionStatement *function;
  size_t declaredGlobals;
  Span span;
};

bool isArithmetic(BinaryOperator operation) {
  return operation <= BinaryOperator::Power;
}

bool isBitwise(BinaryOperator operation) {
  return operation >= BinaryOperator::BitAnd && operation <= BinaryOperator::ShiftRightUnsigned;
}

std::optional<IntegerRange> rangeOf(const Expression &expression) {
  if (expression.type != Type::Number) {
    return std::nullopt;
  }
  if (expression.constant) {
    if (!expression.constant->isInteger) {
      return std::nullopt;
    }
    return IntegerRange{expression.constant->integer, expression.constant->integer};
  }
  if (expression.naturalRange) {
    return expression.naturalRange;
  }
  if (expression.kind == ExpressionKind::Conditional) {
    const auto &conditional = static_cast<const ConditionalExpression &>(expression);
    std::optional<IntegerRange> whenTrue = rangeOf(*conditional.whenTrue);
    std::optional<IntegerRange> whenFalse = rangeOf(*conditional.whenFalse);
    if (!whenTrue || !whenFalse) {
      return std::nullopt;
    }
    return IntegerRange{std::min(whenTrue->lower, whenFalse->lower), std::max(whenTrue->upper, whenFalse->upper)};
  }
  if (expression.kind == ExpressionKind::Binary) {
    const auto &binary = static_cast<const BinaryExpression &>(expression);
    std::optional<IntegerRange> left = rangeOf(*binary.left);
    std::optional<IntegerRange> right = rangeOf(*binary.right);
    if (!left || !right) {
      return std::nullopt;
    }
    if (binary.operation == BinaryOperator::Add) {
      return IntegerRange{left->lower + right->lower, left->upper + right->upper};
    }
    if (binary.operation == BinaryOperator::Subtract) {
      return IntegerRange{left->lower - right->upper, left->upper - right->lower};
    }
  }
  return std::nullopt;
}

bool rangeFits(const Expression &expression, Type target) {
  std::optional<IntegerRange> range = rangeOf(expression);
  if (!range || !isInteger(target)) {
    return false;
  }
  NumericConstant lower;
  lower.isInteger = true;
  lower.integer = range->lower;
  NumericConstant upper = lower;
  upper.integer = range->upper;
  if (!constantFits(lower, target) || !constantFits(upper, target)) {
    return false;
  }
  if (expression.constant || expression.kind != ExpressionKind::Binary) {
    return true;
  }
  const auto &binary = static_cast<const BinaryExpression &>(expression);
  return rangeFits(*binary.left, target) && rangeFits(*binary.right, target);
}

bool isAdaptable(const Expression &expression) {
  if (expression.type != Type::Number) {
    return false;
  }
  if (expression.constant) {
    return true;
  }
  if (expression.kind != ExpressionKind::Conditional) {
    return false;
  }
  const auto &conditional = static_cast<const ConditionalExpression &>(expression);
  return isAdaptable(*conditional.whenTrue) && isAdaptable(*conditional.whenFalse);
}

void adapt(Expression &expression, Type target) {
  if (expression.constant) {
    if (!constantFits(*expression.constant, target)) {
      throw CompileError(expression.span, "this value does not fit in " + typeName(target));
    }
  } else if (expression.kind == ExpressionKind::Binary) {
    auto &binary = static_cast<BinaryExpression &>(expression);
    adapt(*binary.left, target);
    adapt(*binary.right, target);
  } else if (expression.kind == ExpressionKind::Conditional) {
    auto &conditional = static_cast<ConditionalExpression &>(expression);
    adapt(*conditional.whenTrue, target);
    adapt(*conditional.whenFalse, target);
  }
  expression.type = target;
}

void insertCast(ExpressionPointer &expression, Type target) {
  Span span = expression->span;
  expression = std::make_unique<CastExpression>(span, target, std::move(expression));
}

bool isEmptyArray(Type type) {
  return isSequence(type) && (*type.element == Type::Void || isEmptyArray(*type.element));
}

std::optional<NumericConstant> foldConstants(BinaryOperator operation, const NumericConstant &left,
                                             const NumericConstant &right) {
  const __int128 limit = static_cast<__int128>(1) << 62;
  NumericConstant result;
  result.isInteger = left.isInteger && right.isInteger && left.integer < limit && left.integer > -limit &&
                     right.integer < limit && right.integer > -limit;
  __int128 leftInteger = 0;
  __int128 rightInteger = 0;
  if (result.isInteger) {
    leftInteger = left.integer;
    rightInteger = right.integer;
  }
  if (operation == BinaryOperator::Add) {
    result.value = left.value + right.value;
    result.integer = leftInteger + rightInteger;
    return result;
  }
  if (operation == BinaryOperator::Subtract) {
    result.value = left.value - right.value;
    result.integer = leftInteger - rightInteger;
    return result;
  }
  if (operation == BinaryOperator::Multiply) {
    result.value = left.value * right.value;
    result.integer = leftInteger * rightInteger;
    return result;
  }
  return std::nullopt;
}

bool isText(Type type) {
  return type == Type::String || type == Type::Boolean || isNumeric(type);
}

bool isBorrowed(const Expression &expression) {
  if (expression.kind == ExpressionKind::String) {
    return true;
  }
  if (expression.kind == ExpressionKind::Index) {
    return static_cast<const IndexExpression &>(expression).object->type == Type::String;
  }
  if (expression.kind == ExpressionKind::Identifier) {
    const FunctionStatement *function = static_cast<const IdentifierExpression &>(expression).function;
    return function != nullptr && function->kind == FunctionKind::Declaration;
  }
  if (expression.kind != ExpressionKind::Call) {
    return false;
  }
  Builtin builtin = static_cast<const CallExpression &>(expression).builtin;
  return builtin == Builtin::Slice || builtin == Builtin::Trim || builtin == Builtin::View;
}

bool isThis(const Expression &expression) {
  return expression.kind == ExpressionKind::Identifier &&
         static_cast<const IdentifierExpression &>(expression).name == "this";
}

bool isAlwaysTrue(const Expression &condition) {
  return condition.kind == ExpressionKind::Boolean && static_cast<const BooleanExpression &>(condition).value;
}

class Checker {
public:
  explicit Checker(Program &program) : program(program) {}

  void run() {
    scope = &root;
    declareTypes();
    for (const StatementPointer &statement : program.statements) {
      if (statement->kind == StatementKind::Function) {
        auto *function = static_cast<FunctionStatement *>(statement.get());
        declare(function->span, function->name).function = function;
        prepareSignature(*function);
        program.functions.push_back(function);
      }
    }
    hoistVariables(program.statements);
    reserveVariables(program.statements);
    for (const StatementPointer &statement : program.statements) {
      if (statement->kind != StatementKind::Function) {
        checkStatement(*statement);
      }
    }
    std::vector<FunctionStatement *> declared = program.functions;
    for (FunctionStatement *function : declared) {
      checkFunction(*function);
    }
    for (ClassStatement *declaration : program.classes) {
      verifyClass(*declaration);
    }
    finishClosures();
    finishShapes();
    checkInitializationOrder();
  }

private:
  Program &program;
  Scope root;
  Scope *scope = nullptr;
  FunctionStatement *currentFunction = nullptr;
  std::vector<ReturnStatement *> *currentReturns = nullptr;
  std::vector<JumpTarget> jumps;
  std::vector<std::string> pendingLabels;
  bool insideDefer = false;
  Flow flow;
  Flow returnFlow = unreachable;
  const Expression *superCall = nullptr;
  bool allowsPartialThis = false;
  const ClassStatement *staticClass = nullptr;
  std::vector<Frame> frames;
  size_t nextSequence = 1;
  std::unordered_map<std::string, TypeStatement *> typeStatements;
  std::unordered_map<std::string, ClassStatement *> classes;
  std::unordered_map<std::string, EnumStatement *> enums;
  std::unordered_map<const FunctionStatement *, Scope *> homes;
  std::vector<FunctionExpression *> functionExpressions;
  std::vector<IdentifierExpression *> functionReferences;
  std::vector<ClosureSite> closureSites;
  std::vector<KeptSite> keptSites;
  std::vector<std::pair<Shape *, Shape *>> conversions;
  size_t declaredGlobals = 0;
  std::vector<TopLevelCall> topLevelCalls;

  void declareTypeName(Span span, const std::string &name) {
    if (typeFromName(name) || name == "Array" || name == "Slice" || name == "FixedArray") {
      throw CompileError(span, "'" + name + "' is a built-in type");
    }
    if (typeStatements.contains(name) || classes.contains(name) || enums.contains(name)) {
      throw CompileError(span, "'" + name + "' is already declared in this scope");
    }
  }

  void declareTypes() {
    for (const StatementPointer &statement : program.statements) {
      if (statement->kind == StatementKind::TypeDeclaration) {
        auto &type = static_cast<TypeStatement &>(*statement);
        declareTypeName(type.span, type.name);
        typeStatements[type.name] = &type;
        if (type.type.kind == TypeNodeKind::Object) {
          type.shape = createShape(type.name);
        }
      } else if (statement->kind == StatementKind::Class) {
        auto &declaration = static_cast<ClassStatement &>(*statement);
        declareTypeName(declaration.span, declaration.name);
        classes[declaration.name] = &declaration;
        declaration.shape = createShape(declaration.name);
        declaration.shape->declaration = &declaration;
        declare(declaration.span, declaration.name).declaration = &declaration;
        program.classes.push_back(&declaration);
      } else if (statement->kind == StatementKind::Enum) {
        auto &enumeration = static_cast<EnumStatement &>(*statement);
        declareTypeName(enumeration.span, enumeration.name);
        enums[enumeration.name] = &enumeration;
        declare(enumeration.span, enumeration.name).enumeration = &enumeration;
        completeEnum(enumeration);
      }
    }
    for (const StatementPointer &statement : program.statements) {
      if (statement->kind == StatementKind::TypeDeclaration) {
        completeType(static_cast<TypeStatement &>(*statement));
      }
    }
    for (ClassStatement *declaration : program.classes) {
      completeClass(*declaration);
    }
  }

  static const EnumMember *findEnumMember(const EnumStatement &enumeration, const std::string &name) {
    for (const EnumMember &member : enumeration.members) {
      if (member.name == name) {
        return &member;
      }
    }
    return nullptr;
  }

  static std::optional<int64_t> evaluateEnumValue(const EnumStatement &enumeration, size_t known,
                                                  const Expression &value) {
    if (value.kind == ExpressionKind::Number) {
      const NumericConstant &number = static_cast<const NumberExpression &>(value).value;
      if (number.isInteger && constantFits(number, Type::Number32)) {
        return static_cast<int64_t>(number.integer);
      }
      return std::nullopt;
    }
    if (value.kind == ExpressionKind::Identifier) {
      for (size_t index = 0; index < known; index++) {
        if (enumeration.members[index].name == static_cast<const IdentifierExpression &>(value).name) {
          return enumeration.members[index].number;
        }
      }
      return std::nullopt;
    }
    if (value.kind == ExpressionKind::Unary) {
      const auto &unary = static_cast<const UnaryExpression &>(value);
      std::optional<int64_t> operand = evaluateEnumValue(enumeration, known, *unary.operand);
      if (operand && unary.operation == UnaryOperator::Negate) {
        return -*operand;
      }
      if (operand && unary.operation == UnaryOperator::BitNot) {
        return ~*operand;
      }
      return std::nullopt;
    }
    if (value.kind != ExpressionKind::Binary) {
      return std::nullopt;
    }
    const auto &binary = static_cast<const BinaryExpression &>(value);
    std::optional<int64_t> left = evaluateEnumValue(enumeration, known, *binary.left);
    std::optional<int64_t> right = evaluateEnumValue(enumeration, known, *binary.right);
    if (!left || !right) {
      return std::nullopt;
    }
    switch (binary.operation) {
    case BinaryOperator::Add:
      return *left + *right;
    case BinaryOperator::Subtract:
      return *left - *right;
    case BinaryOperator::Multiply:
      return *left * *right;
    case BinaryOperator::BitOr:
      return *left | *right;
    case BinaryOperator::BitAnd:
      return *left & *right;
    case BinaryOperator::ShiftLeft:
      return static_cast<int32_t>(static_cast<uint32_t>(*left) << (*right & 31));
    default:
      return std::nullopt;
    }
  }

  static void completeEnum(EnumStatement &statement) {
    Enumeration &enumeration = statement.enumeration;
    enumeration.name = statement.name;
    if (statement.members.empty()) {
      throw CompileError(statement.span, "an enum needs at least one member");
    }
    const ExpressionPointer &first = statement.members[0].value;
    enumeration.isText = first && first->kind == ExpressionKind::String;
    int64_t next = 0;
    for (size_t index = 0; index < statement.members.size(); index++) {
      EnumMember &member = statement.members[index];
      if (findEnumMember(statement, member.name) != &member) {
        throw CompileError(member.span, "'" + member.name + "' is already declared in '" + statement.name + "'");
      }
      if (enumeration.isText) {
        if (!member.value || member.value->kind != ExpressionKind::String) {
          throw CompileError(member.span, "every member of this enum needs a string value");
        }
        member.text = static_cast<const StringExpression &>(*member.value).value;
        continue;
      }
      if (member.value) {
        std::optional<int64_t> value = evaluateEnumValue(statement, index, *member.value);
        if (!value) {
          throw CompileError(member.value->span, "an enum value must be a whole number known at compile time");
        }
        next = *value;
      }
      if (next < std::numeric_limits<int32_t>::min() || next > std::numeric_limits<int32_t>::max()) {
        throw CompileError(member.span, "an enum value must fit in number32");
      }
      member.number = next;
      if (index == 0) {
        enumeration.lower = next;
        enumeration.upper = next;
      }
      enumeration.lower = std::min(enumeration.lower, next);
      enumeration.upper = std::max(enumeration.upper, next);
      next++;
    }
  }

  void addTypeMembers(Shape &shape, const TypeNode &node) {
    std::set<std::string> own;
    for (const TypeMember &member : node.members) {
      if (!own.insert(member.name).second) {
        throw CompileError(member.span, "'" + member.name + "' is already declared in this type");
      }
      Member result;
      result.name = member.name;
      result.type = resolveType(member.type);
      result.isReadonly = member.isReadonly;
      if (member.isMethod) {
        result.kind = MemberKind::Method;
      }
      if (result.type == Type::Void) {
        throw CompileError(member.span, "a property cannot have type 'void'");
      }
      const Member *existing = findMember(shape, member.name);
      if (existing == nullptr) {
        shape.members.push_back(result);
      } else if (existing->type != result.type || existing->kind != result.kind) {
        throw CompileError(member.span, "'" + member.name + "' already has type '" + typeName(existing->type) + "'");
      }
    }
  }

  void completeType(TypeStatement &statement) {
    if (statement.state == CheckState::Done) {
      return;
    }
    if (statement.state == CheckState::Active) {
      throw CompileError(statement.span, "'" + statement.name + "' refers to itself");
    }
    statement.state = CheckState::Active;
    if (statement.shape == nullptr) {
      statement.resolved = resolveType(statement.type);
      statement.state = CheckState::Done;
      return;
    }
    for (const TypeNode &base : statement.bases) {
      auto entry = typeStatements.find(base.name);
      if (entry == typeStatements.end() || !base.arguments.empty()) {
        throw CompileError(base.span, "cannot find interface '" + base.name + "'");
      }
      completeType(*entry->second);
      Type type = resolveType(base);
      if (type.kind != TypeKind::Object || type.shape->declaration != nullptr) {
        throw CompileError(base.span, "an interface can only extend another interface");
      }
      for (const Member &member : type.shape->members) {
        const Member *existing = findMember(*statement.shape, member.name);
        if (existing == nullptr) {
          statement.shape->members.push_back(member);
        } else if (existing->type != member.type || existing->kind != member.kind) {
          throw CompileError(base.span, "'" + member.name + "' already has type '" + typeName(existing->type) + "'");
        }
      }
    }
    addTypeMembers(*statement.shape, statement.type);
    completeShape(*statement.shape);
    statement.resolved = objectOf(statement.shape);
    statement.state = CheckState::Done;
  }

  static bool derivesFrom(const ClassStatement *candidate, const ClassStatement *base) {
    while (candidate != nullptr) {
      if (candidate == base) {
        return true;
      }
      candidate = candidate->base;
    }
    return false;
  }

  void addClassMember(ClassStatement &declaration, Member member, Span span) {
    member.owner = &declaration;
    for (Member &existing : declaration.shape->members) {
      if (existing.name != member.name) {
        continue;
      }
      if (existing.owner == &declaration) {
        throw CompileError(span, "'" + member.name + "' is already declared in '" + declaration.name + "'");
      }
      if (existing.kind != member.kind || member.kind == MemberKind::Field) {
        throw CompileError(span, "'" + member.name + "' is already declared in '" + existing.owner->name + "'");
      }
      if (existing.access == Access::Private) {
        throw CompileError(span, "'" + member.name + "' is private in '" + existing.owner->name + "'");
      }
      overrideMethod(declaration, existing.method, member.method, span);
      overrideMethod(declaration, existing.setter, member.setter, span);
      existing = std::move(member);
      return;
    }
    overrideMethod(declaration, nullptr, member.method, span);
    overrideMethod(declaration, nullptr, member.setter, span);
    declaration.shape->members.push_back(std::move(member));
  }

  static void overrideMethod(ClassStatement &declaration, FunctionStatement *existing, FunctionStatement *method,
                             Span span) {
    if (method == nullptr) {
      return;
    }
    if (existing == nullptr) {
      method->slot = declaration.virtuals.size();
      declaration.virtuals.push_back(method);
      return;
    }
    bool isSame = existing->parameters.size() == method->parameters.size();
    for (size_t index = 0; isSame && index < method->parameters.size(); index++) {
      isSame = existing->parameters[index].type == method->parameters[index].type;
    }
    if (!isSame) {
      throw CompileError(span, "'" + method->name + "' must take the same parameters as in '" +
                                   existing->owner->name + "'");
    }
    method->overridden = existing;
    method->slot = existing->slot;
    existing->overriders.push_back(method);
    declaration.virtuals[method->slot] = method;
  }

  void prepareMethod(ClassStatement &declaration, FunctionStatement &method) {
    method.owner = &declaration;
    prepareSignature(method);
    program.functions.push_back(&method);
  }

  void completeClass(ClassStatement &declaration) {
    if (declaration.state == CheckState::Done) {
      return;
    }
    if (declaration.state == CheckState::Active) {
      throw CompileError(declaration.span, "'" + declaration.name + "' cannot extend itself");
    }
    declaration.state = CheckState::Active;
    if (!declaration.baseName.empty()) {
      auto entry = classes.find(declaration.baseName);
      if (entry == classes.end()) {
        throw CompileError(declaration.baseSpan, "cannot find class '" + declaration.baseName + "'");
      }
      completeClass(*entry->second);
      declaration.base = entry->second;
      declaration.base->derived.push_back(&declaration);
      declaration.shape->members = declaration.base->shape->members;
      declaration.virtuals = declaration.base->virtuals;
    }
    std::set<std::string> statics;
    for (ClassField &field : declaration.fields) {
      field.type = resolveSimpleType(field.typeNode, field.initializer, "field '" + field.name + "'", field.span);
      if (field.type == Type::Void) {
        throw CompileError(field.span, "a field cannot have type 'void'");
      }
      if (field.isStatic) {
        if (!statics.insert(field.name).second) {
          throw CompileError(field.span, "'" + field.name + "' is already declared in '" + declaration.name + "'");
        }
        field.variable = createVariable(declaration.name + "." + field.name, field.type, field.isReadonly);
        field.variable->isGlobal = true;
        field.variable->globalIndex = std::numeric_limits<size_t>::max();
        continue;
      }
      Member member;
      member.name = field.name;
      member.type = field.type;
      member.isReadonly = field.isReadonly;
      member.access = field.access;
      addClassMember(declaration, std::move(member), field.span);
    }
    if (declaration.constructor) {
      prepareMethod(declaration, *declaration.constructor);
      declaration.constructor->returnType = Type::Void;
      for (const Parameter &parameter : declaration.constructor->parameters) {
        if (parameter.isProperty) {
          Member member;
          member.name = parameter.name;
          member.type = parameter.type;
          member.isReadonly = parameter.isReadonly;
          member.access = parameter.access;
          addClassMember(declaration, std::move(member), parameter.span);
        }
      }
    }
    declaration.initializer = std::make_unique<FunctionStatement>(declaration.span);
    declaration.initializer->name = "initializer";
    declaration.initializer->kind = FunctionKind::Initializer;
    declaration.initializer->returnType = Type::Void;
    declaration.initializer->body = std::make_unique<BlockStatement>(declaration.span);
    prepareMethod(declaration, *declaration.initializer);
    for (const std::unique_ptr<FunctionStatement> &method : declaration.methods) {
      prepareMethod(declaration, *method);
      if (method->isStatic) {
        if (!statics.insert(method->name).second) {
          throw CompileError(method->span, "'" + method->name + "' is already declared in '" + declaration.name + "'");
        }
        continue;
      }
      Member member;
      member.name = method->name;
      member.kind = MemberKind::Method;
      member.access = method->access;
      member.method = method.get();
      addClassMember(declaration, std::move(member), method->span);
    }
    completeAccessors(declaration);
    if (!declaration.isAbstract) {
      for (const Member &member : declaration.shape->members) {
        for (const FunctionStatement *method : {member.method, member.setter}) {
          if (method != nullptr && method->isAbstract) {
            throw CompileError(declaration.span, "'" + declaration.name + "' must implement '" + member.name +
                                                     "' from '" + method->owner->name + "'");
          }
        }
      }
    }
    declaration.shape->isComplete = true;
    declaration.state = CheckState::Done;
  }

  void completeAccessors(ClassStatement &declaration) {
    for (const std::unique_ptr<FunctionStatement> &getter : declaration.getters) {
      prepareMethod(declaration, *getter);
      if (!getter->parameters.empty() || getter->isStatic) {
        throw CompileError(getter->span, "this kind of getter is not supported");
      }
      Member member;
      member.name = getter->name;
      member.kind = MemberKind::Accessor;
      member.access = getter->access;
      member.method = getter.get();
      for (const std::unique_ptr<FunctionStatement> &setter : declaration.setters) {
        if (setter->name == getter->name) {
          member.setter = setter.get();
        }
      }
      if (member.setter != nullptr) {
        prepareSetter(declaration, *member.setter);
      }
      addClassMember(declaration, std::move(member), getter->span);
    }
    for (const std::unique_ptr<FunctionStatement> &setter : declaration.setters) {
      if (setter->owner != nullptr) {
        continue;
      }
      prepareSetter(declaration, *setter);
      Member member;
      member.name = setter->name;
      member.kind = MemberKind::Accessor;
      member.access = setter->access;
      member.setter = setter.get();
      addClassMember(declaration, std::move(member), setter->span);
    }
  }

  void prepareSetter(ClassStatement &declaration, FunctionStatement &setter) {
    prepareMethod(declaration, setter);
    if (setter.parameters.size() != 1 || setter.isStatic || setter.parameters[0].defaultValue ||
        setter.parameters[0].isRest) {
      throw CompileError(setter.span, "a setter takes exactly one value");
    }
    if (setter.returnType && *setter.returnType != Type::Void) {
      throw CompileError(setter.span, "a setter cannot return a value");
    }
    setter.returnType = Type::Void;
  }

  void verifyClass(ClassStatement &declaration) {
    for (const Member &member : declaration.shape->members) {
      if (member.owner != &declaration) {
        continue;
      }
      for (const FunctionStatement *method : {member.method, member.setter}) {
        if (method == nullptr) {
          continue;
        }
        if (method->overridden != nullptr && *method->overridden->returnType != *method->returnType) {
          throw CompileError(method->span, "'" + method->name + "' must return '" +
                                               typeName(*method->overridden->returnType) + "' as in '" +
                                               method->overridden->owner->name + "'");
        }
        if (method->name == "dispose" && member.kind == MemberKind::Method &&
            (!method->parameters.empty() || *method->returnType != Type::Void)) {
          throw CompileError(method->span, "'dispose' must take no parameters and return nothing");
        }
      }
      if (member.kind == MemberKind::Accessor && member.method != nullptr && member.setter != nullptr &&
          *member.method->returnType != member.setter->parameters[0].type) {
        throw CompileError(member.setter->span, "the getter and setter of '" + member.name +
                                                    "' must have the same type");
      }
    }
    if (!declaration.constructor) {
      for (const ClassField &field : declaration.fields) {
        if (!field.isStatic && !field.initializer) {
          throw CompileError(field.span,
                             "field '" + field.name + "' needs an initial value, or a value in the constructor");
        }
      }
    }
    for (const TypeNode &node : declaration.interfaces) {
      Type type = resolveType(node);
      if (type.kind != TypeKind::Object || type.shape->declaration != nullptr) {
        throw CompileError(node.span, "a class can only implement an interface");
      }
      if (std::optional<std::string> problem = conversionProblem(*declaration.shape, *type.shape)) {
        throw CompileError(node.span, "'" + declaration.name + "' does not implement '" + typeName(type) +
                                          "': " + *problem);
      }
    }
  }

  void checkClass(ClassStatement &declaration) {
    staticClass = &declaration;
    for (ClassField &field : declaration.fields) {
      if (!field.isStatic) {
        continue;
      }
      if (field.initializer) {
        checkExpression(field.initializer, &field.type);
        coerce(field.initializer, field.type);
      } else if (!hasDefault(field.type)) {
        throw CompileError(field.span, "static field '" + field.name + "' needs an initial value");
      }
      field.variable->globalIndex = declaredGlobals;
      declaredGlobals++;
    }
    staticClass = nullptr;
  }

  std::optional<Type> inferSimpleType(const Expression &value) {
    if (value.kind == ExpressionKind::Number) {
      return Type::Number;
    }
    if (value.kind == ExpressionKind::Boolean) {
      return Type::Boolean;
    }
    if (value.kind == ExpressionKind::String || value.kind == ExpressionKind::Template) {
      return Type::String;
    }
    if (value.kind == ExpressionKind::New) {
      return resolveType(static_cast<const NewExpression &>(value).typeNode);
    }
    if (value.kind == ExpressionKind::Unary) {
      const auto &unary = static_cast<const UnaryExpression &>(value);
      if (unary.operation == UnaryOperator::Not) {
        return Type::Boolean;
      }
      return inferSimpleType(*unary.operand);
    }
    if (value.kind == ExpressionKind::Member) {
      const auto &member = static_cast<const MemberExpression &>(value);
      if (member.object->kind == ExpressionKind::Identifier) {
        auto entry = enums.find(static_cast<const IdentifierExpression &>(*member.object).name);
        if (entry != enums.end()) {
          return enumType(*entry->second);
        }
      }
    }
    return std::nullopt;
  }

  Type resolveSimpleType(const std::optional<TypeNode> &node, const ExpressionPointer &value, const std::string &shown,
                         Span span) {
    if (node) {
      return resolveType(*node);
    }
    if (value) {
      if (std::optional<Type> type = inferSimpleType(*value)) {
        return *type;
      }
    }
    throw CompileError(span, shown + " needs a type");
  }

  void prepareSignature(FunctionStatement &function, const FunctionContext *context = nullptr) {
    for (size_t index = 0; index < function.parameters.size(); index++) {
      Parameter &parameter = function.parameters[index];
      if (!parameter.typeNode && context != nullptr && index < context->parameters.size()) {
        parameter.type = context->parameters[index];
        if (parameter.isRest) {
          throw CompileError(parameter.span, "a rest parameter needs a type here");
        }
      } else {
        std::string shown = "this parameter";
        if (parameter.name[0] != '%') {
          shown = "parameter '" + parameter.name + "'";
        }
        parameter.type = resolveSimpleType(parameter.typeNode, parameter.defaultValue, shown, parameter.span);
      }
      if (parameter.type == Type::Void) {
        throw CompileError(parameter.span, "a parameter cannot have type 'void'");
      }
      if (parameter.isRest && parameter.type.kind != TypeKind::Array) {
        throw CompileError(parameter.span, "a rest parameter needs an array type, such as number[]");
      }
      if (parameter.defaultValue) {
        function.takesCount = true;
      }
    }
    if (function.returnTypeNode) {
      function.returnType = resolveType(*function.returnTypeNode);
    }
  }

  static Type enumType(const EnumStatement &statement) {
    Type type;
    type.kind = TypeKind::Enum;
    type.enumeration = &statement.enumeration;
    return type;
  }

  Type resolveObjectType(const TypeNode &node) {
    Shape *shape = createShape("");
    addTypeMembers(*shape, node);
    completeShape(*shape);
    return objectOf(shape);
  }

  Type resolveFunctionType(const TypeNode &node) {
    std::vector<Type> parameters;
    for (size_t index = 0; index + 1 < node.arguments.size(); index++) {
      Type type = resolveType(node.arguments[index]);
      if (type == Type::Void) {
        throw CompileError(node.arguments[index].span, "a parameter cannot have type 'void'");
      }
      parameters.push_back(type);
    }
    return functionOf(std::move(parameters), resolveType(node.arguments.back()));
  }

  Type resolveType(const TypeNode &node) {
    if (node.kind == TypeNodeKind::Object) {
      return resolveObjectType(node);
    }
    if (node.kind == TypeNodeKind::Function) {
      return resolveFunctionType(node);
    }
    if (node.kind == TypeNodeKind::Length) {
      throw CompileError(node.span, "this kind of type is not supported yet");
    }
    if (node.name == "Array" || node.name == "Slice") {
      if (node.arguments.size() != 1) {
        throw CompileError(node.span, "'" + node.name + "' needs one element type, such as " + node.name + "<number>");
      }
      TypeKind kind = TypeKind::Slice;
      if (node.name == "Array") {
        kind = TypeKind::Array;
      }
      return sequenceOf(kind, resolveElement(node.arguments[0]));
    }
    if (node.name == "FixedArray") {
      if (node.arguments.size() != 2 || node.arguments[1].kind != TypeNodeKind::Length) {
        throw CompileError(node.span, "'FixedArray' needs an element type and a length, such as FixedArray<number, 4>");
      }
      Type type = sequenceOf(TypeKind::FixedArray, resolveElement(node.arguments[0]), node.arguments[1].length);
      if (storageSize(type) > 1024 * 1024) {
        throw CompileError(node.span, "a FixedArray can take up at most 1 MB, use new Array<...>(length) instead");
      }
      return type;
    }
    std::optional<Type> type = typeFromName(node.name);
    if (auto entry = classes.find(node.name); entry != classes.end()) {
      type = objectOf(entry->second->shape);
    } else if (auto entry = enums.find(node.name); entry != enums.end()) {
      type = enumType(*entry->second);
    } else if (auto entry = typeStatements.find(node.name); entry != typeStatements.end()) {
      if (entry->second->shape != nullptr) {
        type = objectOf(entry->second->shape);
      } else {
        completeType(*entry->second);
        type = entry->second->resolved;
      }
    }
    if (!type) {
      static const std::set<std::string> planned = {"any", "unknown", "never", "null", "undefined", "object",
                                                    "bigint", "symbol"};
      if (planned.contains(node.name)) {
        throw CompileError(node.span, "type '" + node.name + "' is not supported yet");
      }
      throw CompileError(node.span, "cannot find type '" + node.name + "'");
    }
    if (!node.arguments.empty()) {
      throw CompileError(node.span, "'" + node.name + "' does not take type arguments");
    }
    return *type;
  }

  Type resolveElement(const TypeNode &node) {
    Type type = resolveType(node);
    if (type == Type::Void) {
      throw CompileError(node.span, "an array cannot hold 'void'");
    }
    return type;
  }

  static void requireElementType(const Expression &expression) {
    if (isEmptyArray(expression.type)) {
      throw CompileError(expression.span, "this empty array needs a type, such as number[]");
    }
  }

  Symbol &declare(Span span, const std::string &name) {
    auto [entry, inserted] = scope->symbols.try_emplace(name);
    if (!inserted) {
      throw CompileError(span, "'" + name + "' is already declared in this scope");
    }
    return entry->second;
  }

  void reserveVariables(const std::vector<StatementPointer> &statements) {
    for (const StatementPointer &statement : statements) {
      if (statement->kind == StatementKind::Variable) {
        reserveDeclarators(static_cast<const VariableStatement &>(*statement));
      }
    }
  }

  void hoistVariables(const std::vector<StatementPointer> &statements) {
    for (const StatementPointer &statement : statements) {
      hoistFrom(statement.get());
    }
  }

  void hoistFrom(const Statement *statement) {
    if (statement == nullptr) {
      return;
    }
    switch (statement->kind) {
    case StatementKind::Variable: {
      const auto &variables = static_cast<const VariableStatement &>(*statement);
      for (const Declarator &declarator : variables.declarators) {
        if (variables.isHoisted) {
          hoist(declarator);
        }
      }
      return;
    }
    case StatementKind::Block:
      hoistVariables(static_cast<const BlockStatement &>(*statement).statements);
      return;
    case StatementKind::If:
      hoistFrom(static_cast<const IfStatement &>(*statement).whenTrue.get());
      hoistFrom(static_cast<const IfStatement &>(*statement).whenFalse.get());
      return;
    case StatementKind::While:
    case StatementKind::DoWhile:
      hoistFrom(static_cast<const WhileStatement &>(*statement).body.get());
      return;
    case StatementKind::For:
      hoistFrom(static_cast<const ForStatement &>(*statement).initializer.get());
      hoistFrom(static_cast<const ForStatement &>(*statement).body.get());
      return;
    case StatementKind::ForOf:
      hoistFrom(static_cast<const ForOfStatement &>(*statement).body.get());
      return;
    case StatementKind::Label:
      hoistFrom(static_cast<const LabelStatement &>(*statement).body.get());
      return;
    case StatementKind::Switch:
      for (const SwitchClause &clause : static_cast<const SwitchStatement &>(*statement).clauses) {
        hoistFrom(clause.body.get());
      }
      return;
    default:
      return;
    }
  }

  void hoist(const Declarator &declarator) {
    auto entry = scope->symbols.find(declarator.name);
    if (entry != scope->symbols.end() && entry->second.variable != nullptr) {
      return;
    }
    Variable *variable = createVariable(declarator.name, Type::Void, false);
    variable->isHoisted = true;
    variable->isMutated = true;
    variable->lacksInitializer = true;
    if (scope == &root) {
      variable->isGlobal = true;
      variable->globalIndex = std::numeric_limits<size_t>::max();
    } else {
      currentFunction->hoisted.push_back(variable);
    }
    flow.unassigned.insert(variable);
    declare(declarator.span, declarator.name).variable = variable;
  }

  void reserveFunctions(const std::vector<StatementPointer> &statements) {
    for (const StatementPointer &statement : statements) {
      if (statement->kind == StatementKind::Function) {
        auto &function = static_cast<FunctionStatement &>(*statement);
        function.kind = FunctionKind::Closure;
        function.parent = currentFunction;
        prepareSignature(function);
        declare(function.span, function.name).function = &function;
        homes[&function] = scope;
        program.functions.push_back(&function);
      }
    }
  }

  void checkStatements(std::vector<StatementPointer> &statements) {
    reserveFunctions(statements);
    reserveVariables(statements);
    for (StatementPointer &statement : statements) {
      checkStatement(*statement);
    }
    for (StatementPointer &statement : statements) {
      if (statement->kind == StatementKind::Function) {
        checkFunction(static_cast<FunctionStatement &>(*statement));
      }
    }
  }

  void reserveDeclarators(const VariableStatement &statement) {
    if (statement.isHoisted) {
      return;
    }
    for (const Declarator &declarator : statement.declarators) {
      declare(declarator.span, declarator.name);
    }
  }

  const Symbol *lookup(const std::string &name) const {
    for (const Scope *candidate = scope; candidate != nullptr; candidate = candidate->parent) {
      auto entry = candidate->symbols.find(name);
      if (entry != candidate->symbols.end()) {
        return &entry->second;
      }
    }
    return nullptr;
  }

  Variable *createVariable(const std::string &name, Type type, bool isConst) {
    auto variable = std::make_unique<Variable>();
    variable->name = name;
    variable->type = type;
    variable->isConst = isConst;
    variable->owner = currentFunction;
    variable->sequence = nextSequence;
    nextSequence++;
    program.variables.push_back(std::move(variable));
    return program.variables.back().get();
  }

  void enterFunction(FunctionStatement &function, Scope &functionScope, std::vector<ReturnStatement *> &returns) {
    frames.push_back({scope, currentFunction, currentReturns, std::move(jumps), insideDefer, std::move(flow),
                      std::move(returnFlow), superCall});
    scope = &functionScope;
    currentFunction = &function;
    currentReturns = &returns;
    jumps.clear();
    insideDefer = false;
    flow = Flow();
    returnFlow = unreachable;
    superCall = nullptr;
  }

  void leaveFunction() {
    Frame &frame = frames.back();
    scope = frame.scope;
    currentFunction = frame.function;
    currentReturns = frame.returns;
    jumps = std::move(frame.jumps);
    insideDefer = frame.insideDefer;
    flow = std::move(frame.flow);
    returnFlow = std::move(frame.returnFlow);
    superCall = frame.superCall;
    frames.pop_back();
  }

  static std::string describeFunction(const FunctionStatement &function) {
    if (function.name.empty()) {
      return "this function";
    }
    return "'" + function.name + "'";
  }

  void checkFunction(FunctionStatement &function) {
    if (function.state != CheckState::Pending) {
      return;
    }
    function.state = CheckState::Active;

    Scope selfScope;
    selfScope.parent = &root;
    auto home = homes.find(&function);
    if (home != homes.end()) {
      selfScope.parent = home->second;
    }
    if (function.kind == FunctionKind::Closure && !function.name.empty()) {
      selfScope.symbols[function.name].function = &function;
    }
    Scope functionScope;
    functionScope.parent = &selfScope;
    std::vector<ReturnStatement *> returns;
    enterFunction(function, functionScope, returns);

    if (function.isInstance()) {
      function.thisVariable = createVariable("this", objectOf(function.owner->shape), true);
      functionScope.symbols["this"].variable = function.thisVariable;
    }
    for (Parameter &parameter : function.parameters) {
      if (parameter.defaultValue) {
        checkExpression(parameter.defaultValue, &parameter.type);
        coerce(parameter.defaultValue, parameter.type);
      }
      parameter.variable = createVariable(parameter.name, parameter.type, false);
      if (parameter.isProperty) {
        parameter.variable->keptUses++;
      }
      declare(parameter.span, parameter.name).variable = parameter.variable;
    }
    if (function.kind == FunctionKind::Initializer) {
      checkFieldInitializers(*function.owner);
    }
    if (function.kind == FunctionKind::Constructor) {
      startConstructor(function);
    }
    hoistVariables(function.body->statements);
    checkStatements(function.body->statements);
    if (function.kind == FunctionKind::Constructor) {
      finishConstructor(*function.owner);
    }
    bool completes = flow.isReachable && !function.isAbstract;
    leaveFunction();

    if (!function.returnType) {
      function.returnType = inferReturnType(returns);
    }
    for (ReturnStatement *statement : returns) {
      checkReturnValue(*statement, *function.returnType);
    }
    if (*function.returnType != Type::Void && completes) {
      throw CompileError(function.span, describeFunction(function) + " must return a " +
                                            typeName(*function.returnType) + " on every path");
    }
    function.state = CheckState::Done;
  }

  void checkFieldInitializers(ClassStatement &declaration) {
    for (ClassField &field : declaration.fields) {
      if (!field.isStatic && field.initializer) {
        checkExpression(field.initializer, &field.type);
        coerce(field.initializer, field.type);
      }
    }
  }

  void startConstructor(FunctionStatement &function) {
    ClassStatement &declaration = *function.owner;
    noteCall(*declaration.initializer, function.span);
    for (const ClassField &field : declaration.fields) {
      if (!field.isStatic && !field.initializer) {
        flow.unassigned.insert(&field);
      }
    }
    if (declaration.base == nullptr) {
      return;
    }
    const std::vector<StatementPointer> &statements = function.body->statements;
    if (!statements.empty() && statements[0]->kind == StatementKind::Expression) {
      const Expression &first = *static_cast<const ExpressionStatement &>(*statements[0]).expression;
      if (first.kind == ExpressionKind::Call && isSuper(*static_cast<const CallExpression &>(first).callee)) {
        superCall = &first;
        return;
      }
    }
    throw CompileError(function.span, "the constructor of '" + declaration.name + "' must start with super(...)");
  }

  void finishConstructor(const ClassStatement &declaration) {
    Flow end = merge(flow, returnFlow);
    for (const ClassField &field : declaration.fields) {
      if (end.unassigned.contains(&field)) {
        throw CompileError(field.span,
                           "field '" + field.name + "' needs an initial value, or a value in the constructor");
      }
    }
  }

  static bool isSuper(const Expression &expression) {
    return expression.kind == ExpressionKind::Identifier &&
           static_cast<const IdentifierExpression &>(expression).name == "super";
  }

  bool hasPendingFields() const {
    if (currentFunction == nullptr || currentFunction->kind != FunctionKind::Constructor) {
      return false;
    }
    for (const ClassField &field : currentFunction->owner->fields) {
      if (flow.unassigned.contains(&field)) {
        return true;
      }
    }
    return false;
  }

  [[noreturn]] static void failPartialThis(Span span) {
    throw CompileError(span, "'this' can only be used on its own after every field has a value");
  }

  void noteCall(FunctionStatement &function, Span span) {
    if (currentFunction != nullptr) {
      currentFunction->calledFunctions.insert(&function);
    } else {
      topLevelCalls.push_back({&function, declaredGlobals, span});
    }
  }

  void noteMethodCall(FunctionStatement &method, Span span) {
    noteCall(method, span);
    for (FunctionStatement *overrider : method.overriders) {
      noteMethodCall(*overrider, span);
    }
  }

  void noteClosure(FunctionStatement &function, Span span) {
    noteCall(function, span);
    if (currentFunction == &function) {
      return;
    }
    if (currentFunction != nullptr) {
      currentFunction->usedClosures.insert(&function);
    }
    closureSites.push_back({&function, currentFunction, nextSequence, span});
  }

  void ensureReturnType(FunctionStatement &function, Span span) {
    if (function.returnType) {
      return;
    }
    if (function.state == CheckState::Active) {
      throw CompileError(span, "'" + function.name + "' calls itself, so it needs a return type");
    }
    checkFunction(function);
  }

  Type typeOfFunction(FunctionStatement &function, Span span) {
    ensureReturnType(function, span);
    std::vector<Type> parameters;
    for (const Parameter &parameter : function.parameters) {
      parameters.push_back(parameter.type);
    }
    return functionOf(std::move(parameters), *function.returnType);
  }

  Type resolveClosure(FunctionExpression &expression, const FunctionContext *context, bool pads) {
    FunctionStatement &function = *expression.function;
    function.parent = currentFunction;
    prepareSignature(function, context);
    if (context != nullptr && context->result && !function.returnType) {
      if (*context->result == Type::Void && function.isExpressionBody) {
        StatementPointer &last = function.body->statements.back();
        ExpressionPointer value = std::move(static_cast<ReturnStatement &>(*last).value);
        last = std::make_unique<ExpressionStatement>(last->span, std::move(value));
      }
      function.returnType = context->result;
    }
    while (pads && context != nullptr && function.parameters.size() < context->parameters.size()) {
      Parameter unused;
      unused.span = expression.span;
      unused.name = "%unused" + std::to_string(function.parameters.size());
      unused.type = context->parameters[function.parameters.size()];
      function.parameters.push_back(std::move(unused));
    }
    homes[&function] = scope;
    program.functions.push_back(&function);
    checkFunction(function);
    functionExpressions.push_back(&expression);
    noteClosure(function, expression.span);
    if (hasPendingFields() && std::find(function.captures.begin(), function.captures.end(),
                                        currentFunction->thisVariable) != function.captures.end()) {
      failPartialThis(expression.span);
    }
    return typeOfFunction(function, expression.span);
  }

  static void addCapture(FunctionStatement &function, Variable *variable) {
    if (std::find(function.captures.begin(), function.captures.end(), variable) == function.captures.end()) {
      function.captures.push_back(variable);
    }
  }

  void capture(Variable *variable) {
    if (variable->isGlobal || variable->constant) {
      return;
    }
    for (FunctionStatement *function = currentFunction; function != variable->owner; function = function->parent) {
      addCapture(*function, variable);
    }
  }

  void finishClosures() {
    bool changed = true;
    while (changed) {
      changed = false;
      for (FunctionStatement *function : program.functions) {
        for (const FunctionStatement *used : function->usedClosures) {
          std::vector<Variable *> captures = used->captures;
          for (Variable *variable : captures) {
            size_t count = function->captures.size();
            if (variable->owner != function) {
              addCapture(*function, variable);
            }
            changed = changed || function->captures.size() != count;
          }
        }
      }
    }
    for (const FunctionExpression *expression : functionExpressions) {
      if (!expression->isCallback) {
        expression->function->isKept = true;
      }
    }
    for (const IdentifierExpression *reference : functionReferences) {
      if (!reference->isCallback) {
        reference->function->isKept = true;
      }
    }
    for (FunctionStatement *function : program.functions) {
      if (!function->isKept) {
        continue;
      }
      for (Variable *variable : function->captures) {
        variable->isBoxed = variable->isMutated;
      }
    }
    for (FunctionStatement *function : program.functions) {
      std::stable_partition(function->captures.begin(), function->captures.end(),
                            [](const Variable *variable) { return variable->isBoxed; });
    }
    for (const ClosureSite &site : closureSites) {
      for (const Variable *variable : site.function->captures) {
        if (variable->owner == site.user && variable->sequence > site.sequence) {
          throw CompileError(site.span, "this call can use '" + variable->name + "' before it is declared");
        }
      }
    }
    for (const KeptSite &site : keptSites) {
      const Variable *parameter = site.callee->parameters[site.index].variable;
      if (!site.closure->captures.empty() && parameter != nullptr && parameter->keptUses > 0) {
        throw CompileError(site.span, "'" + site.name + "' keeps this function after the call, so store it in a "
                                          "variable first and free it when you are done");
      }
    }
    changed = true;
    while (changed) {
      changed = false;
      for (FunctionStatement *function : program.functions) {
        FunctionStatement *base = function->overridden;
        if (base != nullptr && base->takesCount != function->takesCount) {
          base->takesCount = true;
          function->takesCount = true;
          changed = true;
        }
      }
    }
  }

  void finishShapes() {
    const std::vector<std::unique_ptr<Shape>> &shapes = allShapes();
    for (const std::unique_ptr<Shape> &shape : shapes) {
      for (const std::unique_ptr<Shape> &candidate : shapes) {
        if (objectOf(shape.get()) == objectOf(candidate.get())) {
          shape->canonical = candidate.get();
          candidate->isDynamic = candidate->isDynamic || shape->isDynamic;
          break;
        }
      }
    }
    for (const auto &[source, target] : conversions) {
      std::vector<Shape *> &upcasts = source->canonical->upcasts;
      if (std::find(upcasts.begin(), upcasts.end(), target->canonical) == upcasts.end()) {
        upcasts.push_back(target->canonical);
      }
    }
  }

  Type typeOfMember(const Member &member, Span span) {
    if (member.kind == MemberKind::Method && member.method != nullptr) {
      return typeOfFunction(*member.method, span);
    }
    if (member.kind == MemberKind::Accessor) {
      if (member.method == nullptr) {
        return member.setter->parameters[0].type;
      }
      ensureReturnType(*member.method, span);
      return *member.method->returnType;
    }
    return member.type;
  }

  std::optional<std::string> conversionProblem(const Shape &source, const Shape &target) {
    if (target.declaration != nullptr) {
      if (derivesFrom(source.declaration, target.declaration)) {
        return std::nullopt;
      }
      return "it is not a '" + target.name + "'";
    }
    for (const Member &wanted : target.members) {
      const Member *found = findMember(source, wanted.name);
      if (found == nullptr) {
        return "'" + wanted.name + "' is missing";
      }
      if (found->access != Access::Public) {
        return "'" + wanted.name + "' is not public";
      }
      if (found->kind == MemberKind::Accessor) {
        return "'" + wanted.name + "' is a getter or setter, which is not supported here yet";
      }
      if (found->kind == MemberKind::Method && wanted.kind == MemberKind::Field) {
        return "'" + wanted.name + "' is a method, not a property";
      }
      Span span;
      if (source.declaration != nullptr) {
        span = source.declaration->span;
      }
      Type type = typeOfMember(*found, span);
      if (type != wanted.type) {
        return "'" + wanted.name + "' has type '" + typeName(type) + "' instead of '" + typeName(wanted.type) + "'";
      }
    }
    return std::nullopt;
  }

  void convertObject(ExpressionPointer &expression, Type target) {
    Shape &source = *expression->type.shape;
    if (std::optional<std::string> problem = conversionProblem(source, *target.shape)) {
      throw CompileError(expression->span, "type '" + typeName(expression->type) + "' cannot be used as '" +
                                               typeName(target) + "': " + *problem);
    }
    if (target.shape->declaration == nullptr) {
      target.shape->isDynamic = true;
      conversions.emplace_back(&source, target.shape);
      for (const Member &wanted : target.shape->members) {
        const Member *found = findMember(source, wanted.name);
        if (found->method != nullptr) {
          noteMethodCall(*found->method, expression->span);
        }
      }
    }
    insertCast(expression, target);
  }

  static void decay(ExpressionPointer &expression) {
    if (expression->type.kind != TypeKind::Enum) {
      return;
    }
    const Enumeration &enumeration = *expression->type.enumeration;
    if (enumeration.isText) {
      insertCast(expression, Type::String);
      return;
    }
    insertCast(expression, Type::Number);
    expression->naturalRange = IntegerRange{enumeration.lower, enumeration.upper};
  }

  void coerceElement(ExpressionPointer &element, Type target) {
    if (element->kind != ExpressionKind::Spread) {
      coerce(element, target);
      return;
    }
    if (isEmptyArray(sequenceOf(TypeKind::Array, element->type))) {
      element->type = target;
    }
    if (element->type != target) {
      throw CompileError(element->span, "type '" + typeName(element->type) + "' cannot be used as '" +
                                            typeName(target) + "'");
    }
  }

  void coerceArray(ArrayExpression &array, Type target) {
    if (target.kind == TypeKind::FixedArray && array.elements.size() != target.length) {
      throw CompileError(array.span, "'" + typeName(target) + "' needs exactly " + std::to_string(target.length) +
                                         " values but got " + std::to_string(array.elements.size()));
    }
    for (ExpressionPointer &element : array.elements) {
      if (element->kind == ExpressionKind::Spread && target.kind == TypeKind::FixedArray) {
        throw CompileError(element->span, "a FixedArray needs its values listed one by one");
      }
      coerceElement(element, *target.element);
    }
    array.type = target;
  }

  void coerce(ExpressionPointer &expression, Type target) {
    Type source = expression->type;
    if (source == target) {
      return;
    }
    if (source.kind == TypeKind::Enum && (target == Type::String || isNumeric(target))) {
      decay(expression);
      coerce(expression, target);
      return;
    }
    if (source.kind == TypeKind::Object && target.kind == TypeKind::Object) {
      convertObject(expression, target);
      return;
    }
    if (expression->kind == ExpressionKind::Array && isSequence(target)) {
      Type literal = target;
      if (target.kind == TypeKind::Slice) {
        literal = sequenceOf(TypeKind::Array, *target.element);
      }
      coerceArray(static_cast<ArrayExpression &>(*expression), literal);
      if (target.kind == TypeKind::Slice) {
        insertCast(expression, target);
      }
      return;
    }
    if (source.kind == TypeKind::Array && target.kind == TypeKind::Slice && source.element == target.element) {
      insertCast(expression, target);
      return;
    }
    if (isNumeric(target) && (isAdaptable(*expression) || rangeFits(*expression, target))) {
      adapt(*expression, target);
      return;
    }
    if (widensTo(source, target)) {
      insertCast(expression, target);
      return;
    }
    std::string message = "type '" + typeName(source) + "' cannot be used as '" + typeName(target) + "'";
    if (isNumeric(source) && isNumeric(target)) {
      std::string conversion = typeName(target);
      if (target == Type::Number) {
        conversion = "Number";
      }
      message += " without a conversion, write " + conversion + "(...)";
    }
    throw CompileError(expression->span, message);
  }

  Type unify(ExpressionPointer &left, ExpressionPointer &right, Span span) {
    if (left->type == right->type) {
      return left->type;
    }
    decay(left);
    decay(right);
    if (left->type == right->type) {
      return left->type;
    }
    if (left->type.kind == TypeKind::Object && right->type.kind == TypeKind::Object) {
      if (!conversionProblem(*left->type.shape, *right->type.shape)) {
        coerce(left, right->type);
        return left->type;
      }
      if (!conversionProblem(*right->type.shape, *left->type.shape)) {
        coerce(right, left->type);
        return left->type;
      }
    }
    if (left->kind == ExpressionKind::Array && isSequence(right->type)) {
      coerce(left, right->type);
    } else if (right->kind == ExpressionKind::Array && isSequence(left->type)) {
      coerce(right, left->type);
    } else if (rangeFits(*left, right->type)) {
      coerce(left, right->type);
    } else if (rangeFits(*right, left->type)) {
      coerce(right, left->type);
    } else if (isAdaptable(*left) && isNumeric(right->type)) {
      coerce(left, right->type);
    } else if (isAdaptable(*right) && isNumeric(left->type)) {
      coerce(right, left->type);
    } else if (widensTo(left->type, right->type)) {
      coerce(left, right->type);
    } else if (widensTo(right->type, left->type)) {
      coerce(right, left->type);
    } else {
      std::string message =
          "types '" + typeName(left->type) + "' and '" + typeName(right->type) + "' cannot be mixed";
      if (isNumeric(left->type) && isNumeric(right->type)) {
        message += " without a conversion";
      }
      throw CompileError(span, message);
    }
    return left->type;
  }

  static Type inferReturnType(const std::vector<ReturnStatement *> &returns) {
    std::optional<Type> result;
    bool resultAdapts = false;
    for (const ReturnStatement *statement : returns) {
      if (!statement->value) {
        continue;
      }
      const Expression &value = *statement->value;
      if (isEmptyArray(value.type) && returns.size() > 1) {
        continue;
      }
      requireElementType(value);
      bool adapts = isAdaptable(value);
      if (!result) {
        result = value.type;
        resultAdapts = adapts;
      } else if (resultAdapts && isNumeric(value.type)) {
        result = value.type;
        resultAdapts = adapts;
      } else if (!adapts && widensTo(*result, value.type)) {
        result = value.type;
      }
    }
    return result.value_or(Type::Void);
  }

  void checkReturnValue(ReturnStatement &statement, Type returnType) {
    if (!statement.value) {
      if (returnType != Type::Void) {
        throw CompileError(statement.span, "this return needs a " + typeName(returnType));
      }
      return;
    }
    if (returnType == Type::Void && statement.value->type != Type::Void) {
      throw CompileError(statement.value->span, "a void function cannot return a value");
    }
    coerce(statement.value, returnType);
  }

  JumpTarget &enterJump(bool isLoop, bool needsLabel = false) {
    JumpTarget target;
    target.labels = std::exchange(pendingLabels, {});
    target.isLoop = isLoop;
    target.needsLabel = needsLabel;
    jumps.push_back(std::move(target));
    return jumps.back();
  }

  JumpTarget leaveJump() {
    JumpTarget target = std::move(jumps.back());
    jumps.pop_back();
    return target;
  }

  void checkJump(const JumpStatement &statement) {
    bool isBreak = statement.kind == StatementKind::Break;
    for (size_t index = jumps.size(); index > 0; index--) {
      JumpTarget &target = jumps[index - 1];
      bool matches = !target.needsLabel && (isBreak || target.isLoop);
      if (!statement.label.empty()) {
        matches = std::find(target.labels.begin(), target.labels.end(), statement.label) != target.labels.end();
        if (matches && !isBreak && !target.isLoop) {
          throw CompileError(statement.span, "'" + statement.label + "' is not a loop, so it cannot be continued");
        }
      }
      if (!matches) {
        continue;
      }
      if (isBreak) {
        target.breakFlow = merge(target.breakFlow, flow);
      } else {
        target.continueFlow = merge(target.continueFlow, flow);
      }
      flow = unreachable;
      return;
    }
    if (!statement.label.empty()) {
      throw CompileError(statement.span, "cannot find label '" + statement.label + "'");
    }
    throw CompileError(statement.span, "this is only allowed inside a loop");
  }

  void checkSwitch(SwitchStatement &statement) {
    Type type = checkExpression(statement.value);
    if (!isText(type) && type.kind != TypeKind::Enum) {
      throw CompileError(statement.value->span, "'switch' does not work on '" + typeName(type) + "' yet");
    }
    Flow start = flow;
    enterJump(false);
    flow = unreachable;
    bool hasDefault = false;
    std::set<std::string> covered;
    for (SwitchClause &clause : statement.clauses) {
      Flow previous = std::exchange(flow, start);
      if (clause.test) {
        checkExpression(clause.test);
        coerce(clause.test, type);
        if (type.kind == TypeKind::Enum && clause.test->kind == ExpressionKind::String) {
          covered.insert(static_cast<const StringExpression &>(*clause.test).value);
        } else if (type.kind == TypeKind::Enum && clause.test->constant) {
          covered.insert(std::to_string(static_cast<int64_t>(clause.test->constant->integer)));
        }
        start = flow;
      } else {
        hasDefault = true;
      }
      flow = merge(flow, previous);
      checkBlock(*clause.body);
    }
    if (type.kind == TypeKind::Enum && !hasDefault) {
      hasDefault = true;
      for (const EnumMember &member : enums.at(type.enumeration->name)->members) {
        std::string value = member.text;
        if (!type.enumeration->isText) {
          value = std::to_string(member.number);
        }
        hasDefault = hasDefault && covered.contains(value);
      }
    }
    flow = merge(flow, leaveJump().breakFlow);
    if (!hasDefault) {
      flow = merge(flow, start);
    }
  }

  void checkLabel(LabelStatement &statement) {
    for (const JumpTarget &target : jumps) {
      if (std::find(target.labels.begin(), target.labels.end(), statement.name) != target.labels.end()) {
        throw CompileError(statement.span, "label '" + statement.name + "' is already used here");
      }
    }
    pendingLabels.push_back(statement.name);
    StatementKind kind = statement.body->kind;
    if (kind == StatementKind::Label || kind == StatementKind::While || kind == StatementKind::DoWhile ||
        kind == StatementKind::For || kind == StatementKind::ForOf || kind == StatementKind::Switch) {
      checkStatement(*statement.body);
      return;
    }
    enterJump(false, true);
    checkStatement(*statement.body);
    flow = merge(flow, leaveJump().breakFlow);
  }

  void checkStatement(Statement &statement) {
    switch (statement.kind) {
    case StatementKind::Empty:
    case StatementKind::Function:
      return;
    case StatementKind::Expression:
      checkExpression(static_cast<ExpressionStatement &>(statement).expression);
      return;
    case StatementKind::Variable:
      checkVariables(static_cast<VariableStatement &>(statement));
      return;
    case StatementKind::Block:
      checkBlock(static_cast<BlockStatement &>(statement));
      return;
    case StatementKind::Class:
    case StatementKind::Enum:
    case StatementKind::TypeDeclaration:
      if (scope != &root) {
        throw CompileError(statement.span, "classes, enums and types inside functions or blocks are not supported yet");
      }
      if (statement.kind == StatementKind::Class) {
        checkClass(static_cast<ClassStatement &>(statement));
      }
      return;
    case StatementKind::Switch:
      checkSwitch(static_cast<SwitchStatement &>(statement));
      return;
    case StatementKind::Label:
      checkLabel(static_cast<LabelStatement &>(statement));
      return;
    case StatementKind::If: {
      auto &branch = static_cast<IfStatement &>(statement);
      checkCondition(branch.condition);
      Flow start = flow;
      checkStatement(*branch.whenTrue);
      Flow whenTrue = std::exchange(flow, start);
      if (branch.whenFalse) {
        checkStatement(*branch.whenFalse);
      }
      flow = merge(flow, whenTrue);
      return;
    }
    case StatementKind::While:
    case StatementKind::DoWhile: {
      auto &loop = static_cast<WhileStatement &>(statement);
      enterJump(true);
      Flow exit;
      if (statement.kind == StatementKind::While) {
        checkCondition(loop.condition);
        exit = flow;
        checkStatement(*loop.body);
      } else {
        checkStatement(*loop.body);
        flow = merge(flow, jumps.back().continueFlow);
        checkCondition(loop.condition);
        exit = flow;
      }
      if (isAlwaysTrue(*loop.condition)) {
        exit = unreachable;
      }
      flow = merge(exit, leaveJump().breakFlow);
      return;
    }
    case StatementKind::For:
      checkFor(static_cast<ForStatement &>(statement));
      return;
    case StatementKind::ForOf:
      checkForOf(static_cast<ForOfStatement &>(statement));
      return;
    case StatementKind::Defer: {
      std::vector<JumpTarget> outerJumps = std::exchange(jumps, {});
      Flow start = flow;
      bool wasInsideDefer = insideDefer;
      insideDefer = true;
      checkStatement(*static_cast<DeferStatement &>(statement).body);
      jumps = std::move(outerJumps);
      flow = start;
      insideDefer = wasInsideDefer;
      return;
    }
    case StatementKind::Return: {
      auto &result = static_cast<ReturnStatement &>(statement);
      if (insideDefer) {
        throw CompileError(statement.span, "'return' is not allowed inside 'defer'");
      }
      if (currentFunction == nullptr) {
        throw CompileError(statement.span, "'return' is only allowed inside a function");
      }
      if (result.value) {
        const Type *expected = nullptr;
        if (currentFunction->returnType) {
          expected = &*currentFunction->returnType;
        }
        checkExpression(result.value, expected);
        checkReturnedMemory(*result.value);
      }
      currentReturns->push_back(&result);
      returnFlow = merge(returnFlow, flow);
      flow = unreachable;
      return;
    }
    case StatementKind::Break:
    case StatementKind::Continue:
      checkJump(static_cast<const JumpStatement &>(statement));
      return;
    }
  }

  static void checkReturnedMemory(const Expression &value) {
    if (value.kind == ExpressionKind::Identifier) {
      const Variable *variable = static_cast<const IdentifierExpression &>(value).variable;
      if (variable != nullptr && variable->isUsing) {
        throw CompileError(value.span, "'" + variable->name + "' is freed when this block ends, so it cannot be returned");
      }
    }
    if (value.kind != ExpressionKind::Call) {
      return;
    }
    const auto &call = static_cast<const CallExpression &>(value);
    if (call.builtin != Builtin::View || call.arguments[0]->type.kind != TypeKind::FixedArray ||
        call.arguments[0]->kind != ExpressionKind::Identifier) {
      return;
    }
    const Variable *variable = static_cast<const IdentifierExpression &>(*call.arguments[0]).variable;
    if (!variable->isGlobal) {
      throw CompileError(value.span, "'" + variable->name + "' does not exist after this function returns");
    }
  }

  static void checkFreeable(const Expression &expression) {
    Type type = expression.type;
    if (isBorrowed(expression)) {
      throw CompileError(expression.span, "this does not own any memory, so it cannot be freed");
    }
    if (type != Type::String && type != Type::Allocator && type.kind != TypeKind::Array &&
        type.kind != TypeKind::Object && type.kind != TypeKind::Function) {
      throw CompileError(expression.span, "only strings, arrays, objects, functions and arenas can be freed, not '" +
                                              typeName(type) + "'");
    }
  }

  void checkForOf(ForOfStatement &loop) {
    Scope loopScope;
    loopScope.parent = scope;
    scope = &loopScope;
    declare(loop.nameSpan, loop.name);
    Type type = checkExpression(loop.iterable);
    requireElementType(*loop.iterable);
    Type element = Type::String;
    if (isSequence(type)) {
      element = *type.element;
    } else if (type != Type::String) {
      throw CompileError(loop.iterable->span, "'for...of' needs an array or a string, not '" + typeName(type) + "'");
    }
    loop.variable = createVariable(loop.name, element, loop.isConst);
    loopScope.symbols[loop.name].variable = loop.variable;
    Flow start = flow;
    enterJump(true);
    checkStatement(*loop.body);
    flow = merge(start, leaveJump().breakFlow);
    scope = loopScope.parent;
  }

  void checkVariables(VariableStatement &statement) {
    for (Declarator &declarator : statement.declarators) {
      std::optional<Type> annotation;
      if (declarator.annotation) {
        annotation = resolveType(*declarator.annotation);
      }
      if (annotation == Type::Void) {
        throw CompileError(declarator.span, "a variable cannot have type 'void'");
      }
      Variable *hoisted = nullptr;
      if (statement.isHoisted) {
        hoisted = lookup(declarator.name)->variable;
        if (!annotation && hoisted->type != Type::Void) {
          annotation = hoisted->type;
        }
      }
      Type type = Type::Void;
      if (declarator.initializer) {
        type = checkInitializer(statement, declarator, annotation);
      } else {
        type = *annotation;
      }
      if (hoisted != nullptr) {
        declareHoisted(*hoisted, declarator, type);
        continue;
      }
      Variable *variable = createVariable(declarator.name, type, statement.isConst);
      variable->isUsing = statement.isUsing;
      variable->lacksInitializer = !declarator.initializer;
      if (!declarator.initializer) {
        flow.unassigned.insert(variable);
      }
      if (statement.isConst) {
        variable->constant = declarator.initializer->constant;
        if (declarator.initializer->kind == ExpressionKind::Function) {
          variable->function = static_cast<const FunctionExpression &>(*declarator.initializer).function.get();
        }
      }
      if (scope == &root) {
        variable->isGlobal = true;
        variable->globalIndex = declaredGlobals;
        declaredGlobals++;
      }
      declarator.variable = variable;
      scope->symbols[declarator.name].variable = variable;
    }
  }

  Type checkInitializer(const VariableStatement &statement, Declarator &declarator,
                        const std::optional<Type> &annotation) {
    const Type *expected = nullptr;
    if (annotation) {
      expected = &*annotation;
    }
    if (statement.isConst && declarator.initializer->kind == ExpressionKind::Function) {
      FunctionStatement &function = *static_cast<FunctionExpression &>(*declarator.initializer).function;
      if (function.name.empty()) {
        function.name = declarator.name;
      }
    }
    Type type = checkExpression(declarator.initializer, expected);
    if (annotation) {
      type = *annotation;
    } else {
      requireElementType(*declarator.initializer);
    }
    if (type == Type::Void) {
      throw CompileError(declarator.span, "a variable cannot have type 'void'");
    }
    coerce(declarator.initializer, type);
    if (statement.isUsing) {
      checkFreeable(*declarator.initializer);
    }
    return type;
  }

  void declareHoisted(Variable &variable, Declarator &declarator, Type type) {
    if (variable.type != Type::Void && variable.type != type) {
      throw CompileError(declarator.span, "'" + variable.name + "' already has type '" + typeName(variable.type) + "'");
    }
    variable.type = type;
    if (declarator.initializer) {
      flow.unassigned.erase(&variable);
    }
    if (variable.isGlobal && variable.globalIndex == std::numeric_limits<size_t>::max()) {
      variable.globalIndex = declaredGlobals;
      declaredGlobals++;
    }
    declarator.variable = &variable;
  }

  void checkBlock(BlockStatement &block) {
    Scope blockScope;
    blockScope.parent = scope;
    scope = &blockScope;
    checkStatements(block.statements);
    scope = blockScope.parent;
  }

  void checkFor(ForStatement &loop) {
    Scope loopScope;
    loopScope.parent = scope;
    scope = &loopScope;
    if (loop.initializer) {
      if (loop.initializer->kind == StatementKind::Variable) {
        reserveDeclarators(static_cast<VariableStatement &>(*loop.initializer));
      }
      checkStatement(*loop.initializer);
    }
    Flow exit = unreachable;
    enterJump(true);
    if (loop.condition) {
      checkCondition(loop.condition);
      if (!isAlwaysTrue(*loop.condition)) {
        exit = flow;
      }
    }
    checkStatement(*loop.body);
    flow = merge(flow, jumps.back().continueFlow);
    if (loop.update) {
      checkExpression(loop.update);
    }
    flow = merge(exit, leaveJump().breakFlow);
    scope = loopScope.parent;
  }

  void checkCondition(ExpressionPointer &condition) {
    if (checkExpression(condition) == Type::Void) {
      throw CompileError(condition->span, "a void value cannot be used as a condition");
    }
  }

  Type checkExpression(ExpressionPointer &expression, const Type *expected = nullptr) {
    bool allowsPartial = std::exchange(allowsPartialThis, false);
    if (allowsPartial && isThis(*expression)) {
      allowsPartialThis = true;
    }
    Type type = resolve(expression, expected);
    allowsPartialThis = false;
    expression->type = type;
    return type;
  }

  Type resolve(ExpressionPointer &expression, const Type *expected) {
    switch (expression->kind) {
    case ExpressionKind::Number:
      expression->constant = static_cast<NumberExpression &>(*expression).value;
      return Type::Number;
    case ExpressionKind::Boolean:
      return Type::Boolean;
    case ExpressionKind::String:
      return Type::String;
    case ExpressionKind::Identifier:
      return resolveIdentifier(static_cast<IdentifierExpression &>(*expression));
    case ExpressionKind::Member:
      return resolveMember(expression);
    case ExpressionKind::Index:
      return resolveIndex(static_cast<IndexExpression &>(*expression));
    case ExpressionKind::Array:
      return resolveArray(static_cast<ArrayExpression &>(*expression), expected);
    case ExpressionKind::New:
      return resolveNew(static_cast<NewExpression &>(*expression));
    case ExpressionKind::Template:
      for (ExpressionPointer &part : static_cast<TemplateExpression &>(*expression).parts) {
        checkExpression(part);
        requireText(part);
      }
      return Type::String;
    case ExpressionKind::Object:
      return resolveObject(static_cast<ObjectExpression &>(*expression), expected);
    case ExpressionKind::Function: {
      FunctionContext context;
      const FunctionContext *given = nullptr;
      if (expected != nullptr && expected->kind == TypeKind::Function) {
        context.parameters = expected->signature->parameters;
        context.result = expected->signature->result;
        given = &context;
      }
      return resolveClosure(static_cast<FunctionExpression &>(*expression), given, true);
    }
    case ExpressionKind::Spread:
      throw CompileError(expression->span, "'...' is only allowed in arrays, objects and rest arguments");
    case ExpressionKind::Comma: {
      auto &comma = static_cast<CommaExpression &>(*expression);
      checkExpression(comma.left);
      return checkExpression(comma.right, expected);
    }
    case ExpressionKind::Unary:
      return resolveUnary(static_cast<UnaryExpression &>(*expression));
    case ExpressionKind::Binary:
      return resolveBinary(static_cast<BinaryExpression &>(*expression));
    case ExpressionKind::Logical: {
      auto &logical = static_cast<LogicalExpression &>(*expression);
      checkCondition(logical.left);
      Flow start = flow;
      checkCondition(logical.right);
      flow = start;
      return unify(logical.left, logical.right, logical.span);
    }
    case ExpressionKind::Conditional: {
      auto &conditional = static_cast<ConditionalExpression &>(*expression);
      checkCondition(conditional.condition);
      Flow start = flow;
      checkExpression(conditional.whenTrue, expected);
      Flow whenTrue = std::exchange(flow, start);
      checkExpression(conditional.whenFalse, expected);
      flow = merge(flow, whenTrue);
      if (expected != nullptr && expected->kind == TypeKind::Object &&
          conditional.whenTrue->type != conditional.whenFalse->type) {
        coerce(conditional.whenTrue, *expected);
        coerce(conditional.whenFalse, *expected);
        return *expected;
      }
      return unify(conditional.whenTrue, conditional.whenFalse, conditional.span);
    }
    case ExpressionKind::Assign:
      return resolveAssign(static_cast<AssignExpression &>(*expression));
    case ExpressionKind::Update: {
      auto &update = static_cast<UpdateExpression &>(*expression);
      Type type = resolveTarget(update.target, true);
      if (!isNumeric(type)) {
        throw CompileError(update.span, "only numbers can be incremented or decremented");
      }
      return type;
    }
    case ExpressionKind::Call:
      return resolveCall(expression);
    case ExpressionKind::Cast:
      return expression->type;
    }
    return Type::Void;
  }

  Type resolveIdentifier(IdentifierExpression &identifier) {
    const Symbol *symbol = lookup(identifier.name);
    if (symbol == nullptr) {
      if (identifier.name == "NaN" || identifier.name == "Infinity") {
        double value = std::numeric_limits<double>::infinity();
        if (identifier.name == "NaN") {
          value = std::numeric_limits<double>::quiet_NaN();
        }
        identifier.constant = constantFromDouble(value);
        return Type::Number;
      }
      if (identifier.name == "this") {
        throw CompileError(identifier.span, "'this' is only allowed inside a class");
      }
      if (identifier.name == "super") {
        throw CompileError(identifier.span, "'super' only works for calling a constructor or a method");
      }
      throw CompileError(identifier.span, "cannot find '" + identifier.name + "'");
    }
    if (symbol->declaration != nullptr || symbol->enumeration != nullptr) {
      throw CompileError(identifier.span, "'" + identifier.name + "' cannot be used as a value");
    }
    if (symbol->function != nullptr) {
      return resolveFunctionReference(identifier, *symbol->function);
    }
    if (symbol->variable == nullptr || symbol->variable->type == Type::Void) {
      std::string message = "'" + identifier.name + "' is used before it is declared";
      if (currentFunction != nullptr && !currentFunction->returnType && !currentFunction->name.empty()) {
        message += ", adding a return type to '" + currentFunction->name + "' may fix this";
      }
      throw CompileError(identifier.span, message);
    }
    bool allowsPartial = std::exchange(allowsPartialThis, false);
    if (!allowsPartial && identifier.name == "this" && hasPendingFields()) {
      failPartialThis(identifier.span);
    }
    useVariable(identifier, symbol->variable);
    if (symbol->variable->lacksInitializer) {
      requireAssigned(*symbol->variable, identifier.span);
    }
    return symbol->variable->type;
  }

  void useVariable(IdentifierExpression &identifier, Variable *variable) {
    identifier.variable = variable;
    if (variable->isGlobal && currentFunction != nullptr) {
      currentFunction->usedGlobals.insert(variable);
    }
    if (variable->isGlobal && currentFunction == nullptr &&
        variable->globalIndex == std::numeric_limits<size_t>::max() && !variable->isHoisted) {
      throw CompileError(identifier.span, "'" + variable->name + "' is used before it is declared");
    }
    if (variable->type.kind == TypeKind::Function) {
      variable->keptUses++;
    }
    capture(variable);
  }

  void requireAssigned(const Variable &variable, Span span) {
    const Flow *known = &flow;
    const FunctionStatement *function = currentFunction;
    for (size_t index = frames.size(); function != variable.owner; index--) {
      if (index == 0 || function->kind != FunctionKind::Closure || isDeclaredClosure(*function)) {
        throw CompileError(span, "'" + variable.name + "' needs an initial value, because a function uses it");
      }
      known = &frames[index - 1].flow;
      function = frames[index - 1].function;
    }
    if (known->unassigned.contains(&variable)) {
      throw CompileError(span, "'" + variable.name + "' is used before it has a value");
    }
  }

  bool isDeclaredClosure(const FunctionStatement &function) const {
    auto home = homes.find(&function);
    if (home == homes.end()) {
      return true;
    }
    auto entry = home->second->symbols.find(function.name);
    return entry != home->second->symbols.end() && entry->second.function == &function;
  }

  Type resolveFunctionReference(IdentifierExpression &identifier, FunctionStatement &function) {
    Type type = typeOfFunction(function, identifier.span);
    identifier.function = &function;
    if (function.kind == FunctionKind::Closure) {
      noteClosure(function, identifier.span);
      functionReferences.push_back(&identifier);
    } else {
      noteCall(function, identifier.span);
    }
    return type;
  }

  static void requireText(ExpressionPointer &pointer) {
    decay(pointer);
    const Expression &expression = *pointer;
    if (isText(expression.type)) {
      return;
    }
    std::string message = "'" + typeName(expression.type) + "' cannot be turned into a string yet";
    if (isSequence(expression.type)) {
      message += ", use join(...)";
    }
    throw CompileError(expression.span, message);
  }

  bool isMissing(const Expression &expression) const {
    if (expression.kind != ExpressionKind::Identifier) {
      return false;
    }
    const std::string &name = static_cast<const IdentifierExpression &>(expression).name;
    if (name == "this" && lookup(name) == nullptr) {
      throw CompileError(expression.span, "'this' is only allowed inside a class");
    }
    if (name == "super") {
      throw CompileError(expression.span, "'super' only works for calling a constructor or a method");
    }
    return lookup(name) == nullptr && name != "NaN" && name != "Infinity";
  }

  const ClassStatement *currentClass() const {
    if (currentFunction == nullptr) {
      return staticClass;
    }
    const FunctionStatement *function = currentFunction;
    while (function->parent != nullptr) {
      function = function->parent;
    }
    return function->owner;
  }

  void checkAccess(Access access, const ClassStatement *owner, const std::string &name, Span span) const {
    if (access == Access::Private && currentClass() != owner) {
      throw CompileError(span, "'" + name + "' is private to '" + owner->name + "'");
    }
    if (access == Access::Protected && !derivesFrom(currentClass(), owner)) {
      throw CompileError(span, "'" + name + "' is protected in '" + owner->name + "'");
    }
  }

  const Symbol *symbolOf(const Expression &expression) const {
    if (expression.kind != ExpressionKind::Identifier) {
      return nullptr;
    }
    return lookup(static_cast<const IdentifierExpression &>(expression).name);
  }

  static ClassField *findStaticField(ClassStatement *declaration, const std::string &name) {
    for (; declaration != nullptr; declaration = declaration->base) {
      for (ClassField &field : declaration->fields) {
        if (field.isStatic && field.name == name) {
          return &field;
        }
      }
    }
    return nullptr;
  }

  static FunctionStatement *findStaticMethod(ClassStatement *declaration, const std::string &name) {
    for (; declaration != nullptr; declaration = declaration->base) {
      for (const std::unique_ptr<FunctionStatement> &method : declaration->methods) {
        if (method->isStatic && method->name == name) {
          return method.get();
        }
      }
    }
    return nullptr;
  }

  bool isStaticOwner(const Expression &object) const {
    const Symbol *symbol = symbolOf(object);
    return symbol != nullptr && (symbol->declaration != nullptr || symbol->enumeration != nullptr);
  }

  Type resolveStatic(ExpressionPointer &expression) {
    auto &member = static_cast<MemberExpression &>(*expression);
    const Symbol *symbol = symbolOf(*member.object);
    std::string name = member.property;
    Span span = member.span;
    if (symbol->enumeration != nullptr) {
      const EnumStatement &enumeration = *symbol->enumeration;
      const EnumMember *found = findEnumMember(enumeration, name);
      if (found == nullptr) {
        throw CompileError(span, "'" + name + "' does not exist in '" + enumeration.name + "'");
      }
      if (enumeration.enumeration.isText) {
        expression = std::make_unique<StringExpression>(span, found->text);
      } else {
        NumericConstant constant = constantFromDouble(static_cast<double>(found->number));
        expression = std::make_unique<NumberExpression>(span, constant);
        expression->constant = constant;
      }
      return enumType(enumeration);
    }
    ClassField *field = findStaticField(symbol->declaration, name);
    if (field == nullptr) {
      if (findStaticMethod(symbol->declaration, name) != nullptr) {
        failMethodValue(name, span);
      }
      throw CompileError(span, "'" + name + "' does not exist on '" + symbol->declaration->name + "'");
    }
    checkAccess(field->access, classes.at(field->variable->name.substr(0, field->variable->name.find('.'))), name,
                span);
    auto identifier = std::make_unique<IdentifierExpression>(span, field->variable->name);
    useVariable(*identifier, field->variable);
    expression = std::move(identifier);
    return field->type;
  }

  [[noreturn]] static void failMethodValue(const std::string &name, Span span) {
    throw CompileError(span, "a method cannot be used as a value yet, wrap it in a function such as () => x." + name +
                                 "()");
  }

  const Member &requireMember(const MemberExpression &member, Type type) const {
    const Member *found = findMember(*type.shape, member.property);
    if (found == nullptr) {
      throw CompileError(member.span, "'" + member.property + "' does not exist on '" + typeName(type) + "'");
    }
    checkAccess(found->access, found->owner, found->name, member.span);
    return *found;
  }

  const ClassField *ownField(const std::string &name) const {
    if (currentFunction == nullptr || currentFunction->kind != FunctionKind::Constructor) {
      return nullptr;
    }
    for (const ClassField &field : currentFunction->owner->fields) {
      if (!field.isStatic && field.name == name) {
        return &field;
      }
    }
    return nullptr;
  }

  Type resolveProperty(MemberExpression &member, Type type) {
    const Member &found = requireMember(member, type);
    if (found.kind == MemberKind::Method) {
      failMethodValue(found.name, member.span);
    }
    if (found.kind == MemberKind::Accessor) {
      if (found.method == nullptr) {
        throw CompileError(member.span, "'" + found.name + "' can only be set");
      }
      if (isThis(*member.object) && hasPendingFields()) {
        failPartialThis(member.object->span);
      }
      Type result = typeOfMember(found, member.span);
      member.getter = found.method;
      noteMethodCall(*found.method, member.span);
      return result;
    }
    if (isThis(*member.object)) {
      const ClassField *field = ownField(found.name);
      if (field != nullptr && flow.unassigned.contains(field)) {
        throw CompileError(member.span, "'" + found.name + "' is used before it has a value");
      }
    }
    return found.type;
  }

  static bool isMethodName(const std::string &name) {
    static const std::set<std::string> names = {
        "push", "pop", "view", "join", "map", "filter", "forEach", "reduce", "some", "every", "findIndex", "sort",
        "slice", "indexOf", "includes", "startsWith", "endsWith", "trim", "split", "replace", "charCodeAt",
    };
    return names.contains(name);
  }

  Type resolveMember(ExpressionPointer &expression) {
    auto &member = static_cast<MemberExpression &>(*expression);
    if (isStaticOwner(*member.object)) {
      return resolveStatic(expression);
    }
    if (isMissing(*member.object)) {
      throw CompileError(member.span, "cannot find '" + static_cast<IdentifierExpression &>(*member.object).name + "'");
    }
    allowsPartialThis = true;
    Type type = checkExpression(member.object);
    if (type.kind == TypeKind::Object) {
      return resolveProperty(member, type);
    }
    if (!isSequence(type) && type != Type::String) {
      throw CompileError(member.span, "'" + typeName(type) + "' has no properties");
    }
    if (isMethodName(member.property)) {
      failMethodValue(member.property, member.span);
    }
    if (member.property != "length") {
      throw CompileError(member.span, "'" + member.property + "' on '" + typeName(type) + "' is not supported yet");
    }
    member.naturalRange = IntegerRange{0, maximumLength};
    return Type::Number;
  }

  Type resolveObject(ObjectExpression &object, const Type *expected) {
    Shape *target = nullptr;
    if (expected != nullptr && expected->kind == TypeKind::Object && expected->shape->declaration == nullptr) {
      target = expected->shape;
    }
    std::set<std::string> written;
    std::vector<Member> members;
    auto provide = [&](const std::string &name, Type type, Span span, bool mustMatch) {
      if (target != nullptr) {
        const Member *wanted = findMember(*target, name);
        if (mustMatch && wanted != nullptr && !(wanted->type == type) && !widensTo(type, wanted->type)) {
          throw CompileError(span, "'" + name + "' has type '" + typeName(type) + "' instead of '" +
                                       typeName(wanted->type) + "'");
        }
      }
      for (Member &member : members) {
        if (member.name == name) {
          member.type = type;
          return;
        }
      }
      Member member;
      member.name = name;
      member.type = type;
      members.push_back(std::move(member));
    };
    for (ObjectEntry &entry : object.entries) {
      if (entry.isSpread) {
        Type type = checkExpression(entry.value);
        if (type.kind != TypeKind::Object) {
          throw CompileError(entry.value->span, "only objects can be spread here, not '" + typeName(type) + "'");
        }
        for (const Member &member : type.shape->members) {
          bool isStored = member.kind == MemberKind::Field || type.shape->declaration == nullptr;
          if (isStored && member.access == Access::Public && !entry.excluded.contains(member.name)) {
            provide(member.name, member.type, entry.span, true);
          }
        }
        continue;
      }
      if (!written.insert(entry.name).second) {
        throw CompileError(entry.span, "'" + entry.name + "' appears twice in this object");
      }
      if (target == nullptr) {
        Type type = checkExpression(entry.value);
        requireElementType(*entry.value);
        if (type == Type::Void) {
          throw CompileError(entry.value->span, "a property cannot have type 'void'");
        }
        provide(entry.name, type, entry.span, false);
        continue;
      }
      const Member *wanted = findMember(*target, entry.name);
      if (wanted == nullptr) {
        throw CompileError(entry.span, "'" + entry.name + "' does not exist on '" + typeName(*expected) + "'");
      }
      checkExpression(entry.value, &wanted->type);
      coerce(entry.value, wanted->type);
      provide(entry.name, wanted->type, entry.span, false);
    }
    if (target == nullptr) {
      Shape *shape = createShape("");
      shape->members = std::move(members);
      completeShape(*shape);
      return objectOf(shape);
    }
    for (const Member &wanted : target->members) {
      bool isGiven = false;
      for (const Member &member : members) {
        isGiven = isGiven || member.name == wanted.name;
      }
      if (!isGiven) {
        throw CompileError(object.span, "'" + wanted.name + "' is missing, '" + typeName(*expected) + "' needs it");
      }
    }
    return *expected;
  }

  void checkPosition(ExpressionPointer &position, const std::string &purpose, bool mustBeWhole) {
    checkExpression(position);
    decay(position);
    Type type = position->type;
    if (!isNumeric(type)) {
      throw CompileError(position->span, purpose + " must be a number, not '" + typeName(type) + "'");
    }
    if (rangeFits(*position, Type::Number64)) {
      adapt(*position, Type::Number64);
      return;
    }
    if (mustBeWhole && isAdaptable(*position)) {
      throw CompileError(position->span, purpose + " must be a whole number");
    }
    if (type == Type::Float32) {
      coerce(position, Type::Number);
    }
  }

  Type resolveIndex(IndexExpression &index) {
    Type type = checkExpression(index.object);
    if (!isSequence(type) && type != Type::String) {
      throw CompileError(index.span, "'" + typeName(type) + "' cannot be indexed");
    }
    requireElementType(*index.object);
    checkPosition(index.index, "an index", true);
    if (type == Type::String) {
      return Type::String;
    }
    return *type.element;
  }

  static Type commonElementType(const std::vector<ExpressionPointer> &elements) {
    Type result = elements[0]->type;
    bool resultAdapts = isAdaptable(*elements[0]);
    for (const ExpressionPointer &element : elements) {
      bool replacesNumber = resultAdapts && isNumeric(element->type) && !isAdaptable(*element);
      bool replacesEmpty = isEmptyArray(result) && isSequence(element->type) && !isEmptyArray(element->type);
      if (replacesNumber || replacesEmpty || (!isAdaptable(*element) && widensTo(result, element->type))) {
        result = element->type;
        resultAdapts = false;
      }
    }
    return result;
  }

  Type resolveArray(ArrayExpression &array, const Type *expected) {
    const Type *element = nullptr;
    if (expected != nullptr && isSequence(*expected)) {
      element = expected->element;
    }
    for (ExpressionPointer &value : array.elements) {
      if (value->kind == ExpressionKind::Spread) {
        checkSpread(static_cast<SpreadExpression &>(*value));
      } else if (checkExpression(value, element) == Type::Void) {
        throw CompileError(value->span, "an array cannot hold 'void'");
      }
    }
    if (array.elements.empty()) {
      return sequenceOf(TypeKind::Array, Type::Void);
    }
    Type common = commonElementType(array.elements);
    if (element != nullptr) {
      common = *element;
    }
    for (ExpressionPointer &value : array.elements) {
      coerceElement(value, common);
    }
    return sequenceOf(TypeKind::Array, common);
  }

  void checkSpread(SpreadExpression &spread) {
    Type type = checkExpression(spread.operand);
    if (type == Type::String) {
      throw CompileError(spread.operand->span, "a string cannot be spread, use split(\"\") first");
    }
    if (!isSequence(type)) {
      throw CompileError(spread.operand->span, "only arrays can be spread here, not '" + typeName(type) + "'");
    }
    spread.type = *type.element;
  }

  static bool hasDefault(Type type) {
    return isText(type) || (type.kind == TypeKind::FixedArray && hasDefault(*type.element));
  }

  static FunctionStatement *findConstructor(const ClassStatement *declaration) {
    while (declaration != nullptr) {
      if (declaration->constructor) {
        return declaration->constructor.get();
      }
      declaration = declaration->base;
    }
    return nullptr;
  }

  void noteConstruct(const ClassStatement *declaration, Span span) {
    while (declaration != nullptr) {
      noteCall(*declaration->initializer, span);
      if (declaration->constructor) {
        noteCall(*declaration->constructor, span);
      }
      declaration = declaration->base;
    }
  }

  size_t checkConstruct(const ClassStatement &declaration, std::vector<ExpressionPointer> &arguments, Span span) {
    noteConstruct(&declaration, span);
    FunctionStatement *constructor = findConstructor(&declaration);
    if (constructor != nullptr) {
      return checkArguments(arguments, *constructor, declaration.name, span);
    }
    if (!arguments.empty()) {
      throw CompileError(span, "'" + declaration.name + "' takes 0 arguments but got " +
                                   std::to_string(arguments.size()));
    }
    return 0;
  }

  Type resolveNewClass(NewExpression &expression) {
    const std::string &name = expression.typeNode.name;
    auto entry = classes.find(name);
    if (entry == classes.end()) {
      if (typeStatements.contains(name) || enums.contains(name) || typeFromName(name)) {
        throw CompileError(expression.span, "'" + name + "' is not a class");
      }
      throw CompileError(expression.span, "cannot find class '" + name + "'");
    }
    ClassStatement &declaration = *entry->second;
    if (!expression.typeNode.arguments.empty()) {
      throw CompileError(expression.span, "'" + name + "' does not take type arguments");
    }
    if (declaration.isAbstract) {
      throw CompileError(expression.span, "'" + name + "' is abstract, so it cannot be created directly");
    }
    expression.provided = checkConstruct(declaration, expression.arguments, expression.span);
    return objectOf(declaration.shape);
  }

  void markCallback(Expression &argument) {
    if (argument.kind == ExpressionKind::Function) {
      static_cast<FunctionExpression &>(argument).isCallback = true;
    } else if (argument.kind == ExpressionKind::Identifier) {
      auto &identifier = static_cast<IdentifierExpression &>(argument);
      identifier.isCallback = true;
      if (identifier.variable != nullptr && identifier.type.kind == TypeKind::Function) {
        identifier.variable->keptUses--;
      }
    }
  }

  static FunctionStatement *closureOf(const Expression &argument) {
    if (argument.kind == ExpressionKind::Function) {
      return static_cast<const FunctionExpression &>(argument).function.get();
    }
    if (argument.kind == ExpressionKind::Identifier) {
      return static_cast<const IdentifierExpression &>(argument).function;
    }
    return nullptr;
  }

  size_t checkArguments(std::vector<ExpressionPointer> &arguments, FunctionStatement &function,
                        const std::string &name, Span span) {
    std::vector<Parameter> &parameters = function.parameters;
    bool hasRest = !parameters.empty() && parameters.back().isRest;
    size_t maximum = parameters.size();
    size_t minimum = 0;
    if (hasRest) {
      maximum--;
    }
    for (size_t index = 0; index < maximum; index++) {
      if (!parameters[index].defaultValue) {
        minimum = index + 1;
      }
    }
    size_t count = arguments.size();
    if (count < minimum || (count > maximum && !hasRest)) {
      std::string expected = std::to_string(minimum);
      if (hasRest) {
        expected = "at least " + expected;
      } else if (maximum > minimum) {
        expected += " to " + std::to_string(maximum);
      }
      std::string shown = "'" + name + "'";
      if (name.empty()) {
        shown = "this function";
      }
      throw CompileError(span, shown + " takes " + expected + " arguments but got " + std::to_string(count));
    }
    if (hasRest) {
      packRest(arguments, maximum, span);
    }
    for (size_t index = 0; index < arguments.size(); index++) {
      size_t position = index;
      if (hasRest && index + 1 == arguments.size()) {
        position = parameters.size() - 1;
      }
      ExpressionPointer &argument = arguments[index];
      checkExpression(argument, &parameters[position].type);
      coerce(argument, parameters[position].type);
      markCallback(*argument);
      if (FunctionStatement *closure = closureOf(*argument)) {
        keptSites.push_back({closure, &function, position, name, argument->span});
      }
    }
    if (hasRest) {
      return arguments.size() - 1;
    }
    return arguments.size();
  }

  static void packRest(std::vector<ExpressionPointer> &arguments, size_t start, Span span) {
    std::vector<ExpressionPointer> elements;
    while (arguments.size() > start) {
      elements.insert(elements.begin(), std::move(arguments.back()));
      arguments.pop_back();
    }
    if (!elements.empty()) {
      span = elements[0]->span;
    }
    auto rest = std::make_unique<ArrayExpression>(span, std::move(elements));
    rest->isTemporary = true;
    arguments.push_back(std::move(rest));
  }

  void checkSignature(std::vector<ExpressionPointer> &arguments, const Signature &signature, const std::string &shown,
                      Span span) {
    if (arguments.size() != signature.parameters.size()) {
      throw CompileError(span, shown + " takes " + std::to_string(signature.parameters.size()) +
                                   " arguments but got " + std::to_string(arguments.size()));
    }
    for (size_t index = 0; index < arguments.size(); index++) {
      checkExpression(arguments[index], &signature.parameters[index]);
      coerce(arguments[index], signature.parameters[index]);
      markCallback(*arguments[index]);
    }
  }

  Type resolveNew(NewExpression &expression) {
    if (expression.typeNode.name != "Array" && expression.typeNode.name != "FixedArray") {
      return resolveNewClass(expression);
    }
    Type type = resolveType(expression.typeNode);
    if (!hasDefault(*type.element)) {
      throw CompileError(expression.span, "'" + typeName(*type.element) +
                                              "' has no starting value, begin with [] and use push instead");
    }
    if (type.kind == TypeKind::FixedArray) {
      if (!expression.arguments.empty()) {
        throw CompileError(expression.span, "'new FixedArray' takes no values, its length is part of the type");
      }
      return type;
    }
    if (expression.arguments.size() != 1) {
      throw CompileError(expression.span, "'new Array' takes exactly one length");
    }
    checkPosition(expression.arguments[0], "a length", true);
    return type;
  }

  static void markElementChanged(const Expression &array) {
    const Expression *root = &array;
    while (root->type.kind == TypeKind::FixedArray && root->kind == ExpressionKind::Index) {
      root = static_cast<const IndexExpression &>(*root).object.get();
    }
    if (root->type.kind == TypeKind::FixedArray && root->kind == ExpressionKind::Identifier) {
      static_cast<const IdentifierExpression &>(*root).variable->isMutated = true;
    }
  }

  static bool isStoredField(const Expression &expression) {
    if (expression.kind != ExpressionKind::Member) {
      return false;
    }
    const auto &member = static_cast<const MemberExpression &>(expression);
    return member.object->type.kind == TypeKind::Object && member.getter == nullptr;
  }

  Type resolveTarget(ExpressionPointer &target, bool isRead) {
    if (target->kind == ExpressionKind::Array || target->kind == ExpressionKind::Object) {
      throw CompileError(target->span, "destructuring here is only allowed as its own statement");
    }
    if (target->kind == ExpressionKind::Index) {
      auto &index = static_cast<IndexExpression &>(*target);
      target->type = resolveIndex(index);
      if (index.object->type == Type::String) {
        throw CompileError(target->span, "the characters of a string cannot be changed");
      }
      markElementChanged(*index.object);
      return target->type;
    }
    if (target->kind == ExpressionKind::Member) {
      auto &member = static_cast<MemberExpression &>(*target);
      if (!isStaticOwner(*member.object)) {
        target->type = resolvePropertyTarget(target, isRead);
        return target->type;
      }
      Span span = member.span;
      target->type = resolveStatic(target);
      if (target->kind != ExpressionKind::Identifier) {
        throw CompileError(span, "an enum cannot be changed");
      }
    }
    auto &identifier = static_cast<IdentifierExpression &>(*target);
    if (identifier.variable == nullptr) {
      const Symbol *symbol = lookup(identifier.name);
      if (symbol != nullptr && symbol->function != nullptr) {
        throw CompileError(target->span, "'" + identifier.name + "' is a function and cannot be changed");
      }
      if (!isRead && symbol != nullptr && symbol->variable != nullptr && symbol->variable->lacksInitializer &&
          symbol->variable->type != Type::Void) {
        useVariable(identifier, symbol->variable);
        if (symbol->variable->owner != currentFunction) {
          requireAssigned(*symbol->variable, identifier.span);
        }
        identifier.type = symbol->variable->type;
      } else {
        identifier.type = resolveIdentifier(identifier);
      }
    }
    if (identifier.variable == nullptr) {
      throw CompileError(target->span, "'" + identifier.name + "' cannot be changed");
    }
    if (identifier.variable->isConst) {
      throw CompileError(target->span, "'" + identifier.name + "' is a const and cannot be changed");
    }
    identifier.variable->isMutated = true;
    return identifier.type;
  }

  Type resolvePropertyTarget(ExpressionPointer &target, bool isRead) {
    auto &member = static_cast<MemberExpression &>(*target);
    if (isMissing(*member.object)) {
      throw CompileError(member.span, "cannot find '" + static_cast<IdentifierExpression &>(*member.object).name + "'");
    }
    allowsPartialThis = true;
    Type type = checkExpression(member.object);
    if ((isSequence(type) || type == Type::String) && member.property == "length") {
      throw CompileError(member.span, "'length' cannot be changed directly");
    }
    if (type.kind != TypeKind::Object) {
      throw CompileError(member.span, "'" + typeName(type) + "' has no properties that can be changed");
    }
    const Member &found = requireMember(member, type);
    if (found.kind == MemberKind::Accessor) {
      if (found.setter == nullptr) {
        throw CompileError(member.span, "'" + found.name + "' has no setter and cannot be changed");
      }
      if (isThis(*member.object) && hasPendingFields()) {
        failPartialThis(member.object->span);
      }
      member.setter = found.setter;
      noteMethodCall(*found.setter, member.span);
      if (isRead) {
        return resolveProperty(member, type);
      }
      return found.setter->parameters[0].type;
    }
    if (found.kind == MemberKind::Method) {
      throw CompileError(member.span, "'" + found.name + "' is a method and cannot be changed");
    }
    bool isOwnConstructor = isThis(*member.object) && currentFunction != nullptr &&
                            currentFunction->kind == FunctionKind::Constructor &&
                            currentFunction->owner == found.owner;
    if (found.isReadonly && !isOwnConstructor) {
      throw CompileError(member.span, "'" + found.name + "' is readonly and cannot be changed");
    }
    if (isRead) {
      return resolveProperty(member, type);
    }
    return found.type;
  }

  void markAssigned(const Expression &target) {
    if (target.kind == ExpressionKind::Identifier) {
      flow.unassigned.erase(static_cast<const IdentifierExpression &>(target).variable);
    } else if (target.kind == ExpressionKind::Member) {
      const auto &member = static_cast<const MemberExpression &>(target);
      if (isThis(*member.object)) {
        flow.unassigned.erase(ownField(member.property));
      }
    }
  }

  Type resolveUnary(UnaryExpression &unary) {
    if (unary.operation == UnaryOperator::Not) {
      checkCondition(unary.operand);
      return Type::Boolean;
    }
    checkExpression(unary.operand);
    decay(unary.operand);
    Type type = unary.operand->type;
    if (!isNumeric(type)) {
      throw CompileError(unary.span, "this operator needs a number, not '" + typeName(type) + "'");
    }
    if (unary.operation == UnaryOperator::BitNot) {
      if (type == Type::Float32) {
        throw CompileError(unary.span, "bitwise operators do not work on float32");
      }
      return type;
    }
    if (unary.operand->constant && type == Type::Number) {
      NumericConstant constant = *unary.operand->constant;
      if (unary.operation == UnaryOperator::Negate) {
        constant.value = -constant.value;
        constant.integer = -constant.integer;
      }
      unary.constant = constant;
    }
    if (unary.operation == UnaryOperator::Negate && isInteger(type) && !isSigned(type)) {
      throw CompileError(unary.span, "an unsigned " + typeName(type) + " cannot be negated");
    }
    return type;
  }

  static void checkOperands(BinaryOperator operation, Type type, Span span) {
    if (type == Type::String && operation >= BinaryOperator::Less) {
      return;
    }
    if (!isNumeric(type)) {
      throw CompileError(span, "this operator needs numbers, not '" + typeName(type) + "'");
    }
    if (operation == BinaryOperator::Power && isInteger(type)) {
      throw CompileError(span, "'**' only works on number and float32");
    }
    if (isBitwise(operation) && type == Type::Float32) {
      throw CompileError(span, "bitwise operators do not work on float32");
    }
    if (operation == BinaryOperator::ShiftRightUnsigned && isSigned(type)) {
      throw CompileError(span, "'>>>' needs an unsigned type, not '" + typeName(type) + "'");
    }
  }

  Type resolveBinary(BinaryExpression &binary) {
    checkExpression(binary.left);
    checkExpression(binary.right);
    bool isEquality = binary.operation == BinaryOperator::Equal || binary.operation == BinaryOperator::NotEqual;
    if (!isEquality || binary.left->type != binary.right->type) {
      decay(binary.left);
      decay(binary.right);
    }
    bool hasString = binary.left->type == Type::String || binary.right->type == Type::String;
    bool hasVoid = binary.left->type == Type::Void || binary.right->type == Type::Void;
    if (binary.operation == BinaryOperator::Add && hasString && !hasVoid) {
      requireText(binary.left);
      requireText(binary.right);
      return Type::String;
    }
    Type type = unify(binary.left, binary.right, binary.span);
    if (binary.operation == BinaryOperator::Equal || binary.operation == BinaryOperator::NotEqual) {
      if (type == Type::Void) {
        throw CompileError(binary.span, "void values cannot be compared");
      }
      if (type.kind == TypeKind::Slice || type.kind == TypeKind::FixedArray || type.kind == TypeKind::Function) {
        throw CompileError(binary.span, "'" + typeName(type) + "' values cannot be compared yet");
      }
      return Type::Boolean;
    }
    checkOperands(binary.operation, type, binary.span);
    if (!isArithmetic(binary.operation) && !isBitwise(binary.operation)) {
      return Type::Boolean;
    }
    if (type == Type::Number && binary.left->constant && binary.right->constant) {
      binary.constant = foldConstants(binary.operation, *binary.left->constant, *binary.right->constant);
    }
    return type;
  }

  Type resolveAssign(AssignExpression &assign) {
    Type type = resolveTarget(assign.target, assign.operation.has_value());
    checkExpression(assign.value, &type);
    if (type == Type::String && assign.operation == BinaryOperator::Add && assign.value->type != Type::Void) {
      requireText(assign.value);
      return type;
    }
    coerce(assign.value, type);
    if (!assign.operation) {
      markAssigned(*assign.target);
    }
    if (assign.operation) {
      checkOperands(*assign.operation, type, assign.span);
    }
    return type;
  }

  static bool isConsoleLog(const Expression &callee) {
    if (callee.kind != ExpressionKind::Member) {
      return false;
    }
    const auto &member = static_cast<const MemberExpression &>(callee);
    return member.property == "log" && member.object->kind == ExpressionKind::Identifier &&
           static_cast<const IdentifierExpression &>(*member.object).name == "console";
  }

  Type resolveCall(ExpressionPointer &expression) {
    auto &call = static_cast<CallExpression &>(*expression);
    if (isConsoleLog(*call.callee) && lookup("console") == nullptr) {
      return resolveConsoleLog(call);
    }
    if (isSuper(*call.callee)) {
      return resolveSuperConstructor(call);
    }
    if (call.callee->kind == ExpressionKind::Member) {
      return resolveMethod(call);
    }
    if (call.callee->kind == ExpressionKind::Identifier) {
      const std::string name = static_cast<IdentifierExpression &>(*call.callee).name;
      const Symbol *symbol = lookup(name);
      if (symbol == nullptr) {
        if (std::optional<Type> result = resolveBuiltin(call, name)) {
          return *result;
        }
        return resolveConversion(expression, name);
      }
      if (symbol->declaration != nullptr) {
        throw CompileError(call.span, "'" + name + "' is a class, so it needs 'new'");
      }
      if (symbol->function != nullptr) {
        return resolveFunctionCall(call, *symbol->function);
      }
    }
    return resolveValueCall(call);
  }

  Type resolveValueCall(CallExpression &call) {
    Type type = checkExpression(call.callee);
    std::string shown = "this function";
    Variable *variable = nullptr;
    if (call.callee->kind == ExpressionKind::Identifier) {
      const auto &identifier = static_cast<const IdentifierExpression &>(*call.callee);
      shown = "'" + identifier.name + "'";
      variable = identifier.variable;
    } else if (call.callee->kind == ExpressionKind::Member) {
      shown = "'" + static_cast<const MemberExpression &>(*call.callee).property + "'";
    }
    if (type.kind != TypeKind::Function) {
      if (shown == "this function") {
        shown = "this";
      }
      throw CompileError(call.span, shown + " is not a function");
    }
    if (variable != nullptr) {
      variable->keptUses--;
    }
    if (variable != nullptr && variable->function != nullptr) {
      call.callKind = CallKind::Function;
      call.function = variable->function;
      call.provided = checkArguments(call.arguments, *variable->function, variable->name, call.span);
      return *variable->function->returnType;
    }
    if (call.callee->kind == ExpressionKind::Function) {
      markCallback(*call.callee);
      call.callKind = CallKind::Function;
      call.function = static_cast<const FunctionExpression &>(*call.callee).function.get();
      call.provided = checkArguments(call.arguments, *call.function, call.function->name, call.span);
      return type.signature->result;
    }
    call.callKind = CallKind::Value;
    checkSignature(call.arguments, *type.signature, shown, call.span);
    return type.signature->result;
  }

  Type resolveSuperConstructor(CallExpression &call) {
    if (&call != superCall) {
      throw CompileError(call.span, "'super(...)' is only allowed as the first statement of a constructor");
    }
    superCall = nullptr;
    call.callKind = CallKind::SuperConstructor;
    call.provided = checkConstruct(*currentFunction->owner->base, call.arguments, call.span);
    return Type::Void;
  }

  Type resolveSuperMethod(CallExpression &call, MemberExpression &member) {
    const ClassStatement *declaration = currentClass();
    if (lookup("this") == nullptr || declaration == nullptr || declaration->base == nullptr) {
      throw CompileError(member.object->span, "'super' needs a class that extends another class");
    }
    static_cast<IdentifierExpression &>(*member.object).name = "this";
    checkExpression(member.object);
    const Member &found = requireMember(member, objectOf(declaration->base->shape));
    if (found.kind != MemberKind::Method || found.method->isAbstract) {
      throw CompileError(member.span, "'" + found.name + "' is not a method that can be called with 'super'");
    }
    ensureReturnType(*found.method, call.span);
    noteCall(*found.method, call.span);
    call.callKind = CallKind::SuperMethod;
    call.function = found.method;
    call.provided = checkArguments(call.arguments, *found.method, found.name, call.span);
    return *found.method->returnType;
  }

  Type resolveObjectMethod(CallExpression &call, MemberExpression &member) {
    const Member &found = requireMember(member, member.object->type);
    if (found.kind != MemberKind::Method) {
      return resolveValueCall(call);
    }
    if (found.method == nullptr) {
      call.callKind = CallKind::Interface;
      checkSignature(call.arguments, *found.type.signature, "'" + found.name + "'", call.span);
      return found.type.signature->result;
    }
    ensureReturnType(*found.method, call.span);
    noteMethodCall(*found.method, call.span);
    call.callKind = CallKind::Method;
    call.function = found.method;
    call.provided = checkArguments(call.arguments, *found.method, found.name, call.span);
    return *found.method->returnType;
  }

  Type resolveStaticMethod(CallExpression &call, const MemberExpression &member) {
    const Symbol *symbol = symbolOf(*member.object);
    if (symbol->declaration != nullptr) {
      if (FunctionStatement *method = findStaticMethod(symbol->declaration, member.property)) {
        checkAccess(method->access, method->owner, method->name, member.span);
        return resolveFunctionCall(call, *method);
      }
    }
    return resolveValueCall(call);
  }

  static bool acceptsIndex(Type type) {
    return type == Type::Number || type == Type::Number32 || type == Type::Number64;
  }

  Type resolveCallback(CallExpression &call, const std::string &name, FunctionContext context, size_t position) {
    ExpressionPointer &argument = call.arguments[0];
    if (argument->kind == ExpressionKind::Function) {
      argument->type = resolveClosure(static_cast<FunctionExpression &>(*argument), &context, false);
    } else {
      checkExpression(argument);
    }
    if (argument->type.kind != TypeKind::Function) {
      throw CompileError(argument->span, "'" + name + "' needs a function, not '" + typeName(argument->type) + "'");
    }
    const Signature &signature = *argument->type.signature;
    if (signature.parameters.size() > context.parameters.size()) {
      throw CompileError(argument->span, "a function for '" + name + "' takes at most " +
                                             std::to_string(context.parameters.size()) + " parameters");
    }
    for (size_t index = 0; index < signature.parameters.size(); index++) {
      Type given = context.parameters[index];
      Type wanted = signature.parameters[index];
      if (given != wanted && !(index == position && acceptsIndex(wanted))) {
        throw CompileError(argument->span, "this function takes '" + typeName(wanted) + "' but '" + name +
                                               "' gives it '" + typeName(given) + "'");
      }
    }
    markCallback(*argument);
    return signature.result;
  }

  std::optional<Type> resolveCallbackMethod(CallExpression &call, MemberExpression &member) {
    const std::string &name = member.property;
    Type type = member.object->type;
    Type element = *type.element;
    FunctionContext context = {{element, Type::Number, type}, std::nullopt};
    if (name == "forEach") {
      requireCount(call, name, 1, 1);
      context.result = Type::Void;
      resolveCallback(call, name, context, 1);
      return useBuiltin(call, Builtin::ForEach, Type::Void);
    }
    if (name == "map") {
      requireCount(call, name, 1, 1);
      Type result = resolveCallback(call, name, context, 1);
      if (result == Type::Void) {
        throw CompileError(call.arguments[0]->span, "the function for 'map' returns nothing, use forEach instead");
      }
      return useBuiltin(call, Builtin::Map, sequenceOf(TypeKind::Array, result));
    }
    if (name == "filter" || name == "some" || name == "every" || name == "findIndex") {
      requireCount(call, name, 1, 1);
      if (resolveCallback(call, name, context, 1) == Type::Void) {
        throw CompileError(call.arguments[0]->span, "the function for '" + name + "' must return a value");
      }
      if (name == "filter") {
        return useBuiltin(call, Builtin::Filter, sequenceOf(TypeKind::Array, element));
      }
      if (name == "some") {
        return useBuiltin(call, Builtin::Some, Type::Boolean);
      }
      if (name == "every") {
        return useBuiltin(call, Builtin::Every, Type::Boolean);
      }
      call.naturalRange = IntegerRange{-1, maximumLength};
      return useBuiltin(call, Builtin::FindIndex, Type::Number);
    }
    if (name == "reduce") {
      if (call.arguments.size() != 2) {
        throw CompileError(call.span, "'reduce' needs a function and a starting value");
      }
      Type start = checkExpression(call.arguments[1]);
      requireElementType(*call.arguments[1]);
      if (start == Type::Void) {
        throw CompileError(call.arguments[1]->span, "the starting value cannot be 'void'");
      }
      context.parameters.insert(context.parameters.begin(), start);
      context.result = start;
      if (call.arguments[0]->kind == ExpressionKind::Function) {
        const auto &function = *static_cast<const FunctionExpression &>(*call.arguments[0]).function;
        if (!function.parameters.empty() && function.parameters[0].typeNode) {
          start = resolveType(*function.parameters[0].typeNode);
          context.parameters[0] = start;
          context.result = start;
          coerce(call.arguments[1], start);
        }
      }
      Type result = resolveCallback(call, name, context, 2);
      if (result != start) {
        throw CompileError(call.arguments[0]->span, "the function for 'reduce' returns '" + typeName(result) +
                                                        "' but the starting value is '" + typeName(start) + "'");
      }
      return useBuiltin(call, Builtin::Reduce, start);
    }
    if (name == "sort") {
      requireCount(call, name, 0, 1);
      if (type.kind == TypeKind::FixedArray) {
        throw CompileError(call.span, "sort a FixedArray through a view, such as list.view().sort(...)");
      }
      if (call.arguments.empty()) {
        if (element != Type::String) {
          throw CompileError(call.span, "sorting '" + typeName(type) +
                                            "' needs a function that compares two values, such as (a, b) => a - b");
        }
        return useBuiltin(call, Builtin::Sort, type);
      }
      Type result = resolveCallback(call, name, {{element, element}, std::nullopt}, 2);
      if (!isNumeric(result)) {
        throw CompileError(call.arguments[0]->span, "the function for 'sort' must return a number");
      }
      return useBuiltin(call, Builtin::Sort, type);
    }
    return std::nullopt;
  }

  static void requireCount(const CallExpression &call, const std::string &name, size_t minimum, size_t maximum) {
    size_t count = call.arguments.size();
    if (count >= minimum && count <= maximum) {
      return;
    }
    std::string expected = std::to_string(minimum);
    if (maximum > minimum) {
      expected += " to " + std::to_string(maximum);
    }
    throw CompileError(call.span, "'" + name + "' takes " + expected + " arguments but got " + std::to_string(count));
  }

  static Type useBuiltin(CallExpression &call, Builtin builtin, Type result) {
    call.callKind = CallKind::Builtin;
    call.builtin = builtin;
    return result;
  }

  void checkArgument(ExpressionPointer &argument, Type type) {
    checkExpression(argument, &type);
    coerce(argument, type);
  }

  std::optional<Type> resolveBuiltin(CallExpression &call, const std::string &name) {
    if (name == "free") {
      requireCount(call, name, 1, 1);
      checkExpression(call.arguments[0]);
      checkFreeable(*call.arguments[0]);
      return useBuiltin(call, Builtin::Free, Type::Void);
    }
    if (name == "createArena") {
      requireCount(call, name, 0, 0);
      return useBuiltin(call, Builtin::CreateArena, Type::Allocator);
    }
    if (name == "getAllocator") {
      requireCount(call, name, 0, 0);
      return useBuiltin(call, Builtin::GetAllocator, Type::Allocator);
    }
    if (name == "resetArena") {
      requireCount(call, name, 1, 1);
      checkArgument(call.arguments[0], Type::Allocator);
      return useBuiltin(call, Builtin::ResetArena, Type::Void);
    }
    if (name == "setAllocator") {
      requireCount(call, name, 1, 1);
      checkArgument(call.arguments[0], Type::Allocator);
      return useBuiltin(call, Builtin::SetAllocator, Type::Allocator);
    }
    if (name == "String") {
      requireCount(call, name, 1, 1);
      checkExpression(call.arguments[0]);
      requireText(call.arguments[0]);
      return useBuiltin(call, Builtin::ToString, Type::String);
    }
    return std::nullopt;
  }

  Type resolveMethod(CallExpression &call) {
    auto &member = static_cast<MemberExpression &>(*call.callee);
    if (isSuper(*member.object)) {
      return resolveSuperMethod(call, member);
    }
    if (isStaticOwner(*member.object)) {
      return resolveStaticMethod(call, member);
    }
    if (isMissing(*member.object)) {
      throw CompileError(member.span, "this cannot be called yet");
    }
    if (isThis(*member.object) && lookup("this") != nullptr) {
      const Member *found = findMember(*lookup("this")->variable->type.shape, member.property);
      allowsPartialThis = found != nullptr && found->kind == MemberKind::Field;
    }
    Type type = checkExpression(member.object);
    if (type.kind == TypeKind::Object) {
      return resolveObjectMethod(call, member);
    }
    if (type.kind == TypeKind::Enum && member.property == "toString") {
      decay(member.object);
      type = member.object->type;
    }
    Type result = Type::Void;
    if (type == Type::String) {
      result = resolveStringMethod(call, member.property);
    } else if (isSequence(type)) {
      result = resolveArrayMethod(call, member);
    } else if (isText(type) && member.property == "toString") {
      requireCount(call, member.property, 0, 0);
      result = useBuiltin(call, Builtin::ToString, Type::String);
    } else {
      throw CompileError(member.span, "this cannot be called yet");
    }
    call.arguments.insert(call.arguments.begin(), std::move(member.object));
    return result;
  }

  Type resolveStringMethod(CallExpression &call, const std::string &name) {
    std::vector<ExpressionPointer> &arguments = call.arguments;
    if (name == "slice") {
      requireCount(call, name, 0, 2);
      for (ExpressionPointer &argument : arguments) {
        checkPosition(argument, "a position", false);
      }
      return useBuiltin(call, Builtin::Slice, Type::String);
    }
    if (name == "indexOf") {
      requireCount(call, name, 1, 2);
      checkArgument(arguments[0], Type::String);
      if (arguments.size() == 2) {
        checkPosition(arguments[1], "a position", false);
      }
      call.naturalRange = IntegerRange{-1, maximumLength};
      return useBuiltin(call, Builtin::IndexOf, Type::Number);
    }
    if (name == "includes" || name == "startsWith" || name == "endsWith") {
      requireCount(call, name, 1, 1);
      checkArgument(arguments[0], Type::String);
      Builtin builtin = Builtin::Includes;
      if (name == "startsWith") {
        builtin = Builtin::StartsWith;
      } else if (name == "endsWith") {
        builtin = Builtin::EndsWith;
      }
      return useBuiltin(call, builtin, Type::Boolean);
    }
    if (name == "trim") {
      requireCount(call, name, 0, 0);
      return useBuiltin(call, Builtin::Trim, Type::String);
    }
    if (name == "split") {
      requireCount(call, name, 1, 1);
      checkArgument(arguments[0], Type::String);
      return useBuiltin(call, Builtin::Split, sequenceOf(TypeKind::Array, Type::String));
    }
    if (name == "replace") {
      requireCount(call, name, 2, 2);
      checkArgument(arguments[0], Type::String);
      checkArgument(arguments[1], Type::String);
      return useBuiltin(call, Builtin::Replace, Type::String);
    }
    if (name == "charCodeAt") {
      requireCount(call, name, 1, 1);
      checkPosition(arguments[0], "an index", true);
      call.naturalRange = IntegerRange{0, 255};
      return useBuiltin(call, Builtin::CharCodeAt, Type::Number);
    }
    if (name == "toString") {
      requireCount(call, name, 0, 0);
      return useBuiltin(call, Builtin::ToString, Type::String);
    }
    throw CompileError(call.span, "'" + name + "' on 'string' is not supported yet");
  }

  Type resolveArrayMethod(CallExpression &call, MemberExpression &member) {
    const std::string &name = member.property;
    std::vector<ExpressionPointer> &arguments = call.arguments;
    Type type = member.object->type;
    requireElementType(*member.object);
    bool isGrowable = type.kind == TypeKind::Array;
    if (std::optional<Type> result = resolveCallbackMethod(call, member)) {
      return *result;
    }
    if (name == "push" && isGrowable) {
      if (arguments.empty()) {
        throw CompileError(call.span, "'push' needs at least one value");
      }
      for (ExpressionPointer &argument : arguments) {
        if (argument->kind == ExpressionKind::Spread) {
          throw CompileError(argument->span, "spreading into 'push' is not supported yet, use a loop");
        }
        checkArgument(argument, *type.element);
      }
      call.naturalRange = IntegerRange{0, maximumLength};
      return useBuiltin(call, Builtin::Push, Type::Number);
    }
    if (name == "pop" && isGrowable) {
      requireCount(call, name, 0, 0);
      return useBuiltin(call, Builtin::Pop, *type.element);
    }
    if ((name == "push" || name == "pop") && !isGrowable) {
      throw CompileError(call.span, "a '" + typeName(type) + "' cannot change its length");
    }
    if (name == "view") {
      requireCount(call, name, 0, 2);
      ExpressionKind kind = member.object->kind;
      if (type.kind == TypeKind::FixedArray && kind != ExpressionKind::Identifier && kind != ExpressionKind::Index &&
          !isStoredField(*member.object)) {
        throw CompileError(call.span, "store this FixedArray in a variable before taking a view of it");
      }
      markElementChanged(*member.object);
      for (ExpressionPointer &argument : arguments) {
        checkPosition(argument, "a position", false);
      }
      return useBuiltin(call, Builtin::View, sequenceOf(TypeKind::Slice, *type.element));
    }
    if (name == "join") {
      requireCount(call, name, 0, 1);
      if (!isText(*type.element)) {
        throw CompileError(call.span, "'" + typeName(type) + "' cannot be joined into a string yet");
      }
      if (!arguments.empty()) {
        checkArgument(arguments[0], Type::String);
      }
      return useBuiltin(call, Builtin::Join, Type::String);
    }
    std::string message = "'" + name + "' on '" + typeName(type) + "' is not supported yet";
    if (name == "slice") {
      message += ", use view(...) to look at part of it without copying";
    }
    throw CompileError(call.span, message);
  }

  Type resolveConsoleLog(CallExpression &call) {
    call.callKind = CallKind::ConsoleLog;
    for (ExpressionPointer &argument : call.arguments) {
      if (checkExpression(argument) == Type::Void) {
        throw CompileError(argument->span, "printing a void value is not supported yet");
      }
      decay(argument);
      if (!isText(argument->type)) {
        std::string message = "printing '" + typeName(argument->type) + "' is not supported yet";
        if (isSequence(argument->type)) {
          message += ", use join(...)";
        }
        throw CompileError(argument->span, message);
      }
    }
    if (call.arguments.size() > 1 && call.arguments[0]->kind == ExpressionKind::String) {
      const std::string &text = static_cast<StringExpression &>(*call.arguments[0]).value;
      for (size_t index = 0; index + 1 < text.size(); index++) {
        if (text[index] == '%' && std::string("sdifjoOc%").find(text[index + 1]) != std::string::npos) {
          throw CompileError(call.arguments[0]->span, "console.log format codes are not supported yet");
        }
      }
    }
    return Type::Void;
  }

  Type resolveConversion(ExpressionPointer &expression, const std::string &name) {
    auto &call = static_cast<CallExpression &>(*expression);
    std::optional<Type> target;
    if (name == "Number") {
      target = Type::Number;
    } else {
      target = typeFromName(name);
      if (target && (!isNumeric(*target) || *target == Type::Number)) {
        target = std::nullopt;
      }
    }
    if (!target) {
      throw CompileError(call.span, "cannot find function '" + name + "'");
    }
    if (call.arguments.size() != 1) {
      throw CompileError(call.span, name + "(...) takes exactly one value");
    }
    ExpressionPointer operand = std::move(call.arguments[0]);
    checkExpression(operand);
    decay(operand);
    Type source = operand->type;
    if (source == Type::String && *target == Type::Number) {
      call.arguments[0] = std::move(operand);
      return useBuiltin(call, Builtin::ToNumber, Type::Number);
    }
    if (source == Type::String) {
      throw CompileError(call.span, "convert the string with Number(...) first, then use " + name + "(...)");
    }
    if (!isNumeric(source) && source != Type::Boolean) {
      throw CompileError(operand->span, "converting '" + typeName(source) + "' to a number is not supported yet");
    }
    bool isWholeConstant = operand->constant && operand->constant->isInteger;
    if ((isAdaptable(*operand) && isWholeConstant) || rangeFits(*operand, *target)) {
      adapt(*operand, *target);
    }
    expression = std::make_unique<CastExpression>(call.span, *target, std::move(operand));
    return *target;
  }

  Type resolveFunctionCall(CallExpression &call, FunctionStatement &function) {
    call.callKind = CallKind::Function;
    call.function = &function;
    call.provided = checkArguments(call.arguments, function, function.name, call.span);
    if (function.kind == FunctionKind::Closure) {
      noteClosure(function, call.span);
    } else {
      noteCall(function, call.span);
    }
    ensureReturnType(function, call.span);
    return *function.returnType;
  }

  void checkInitializationOrder() const {
    for (const TopLevelCall &call : topLevelCalls) {
      std::set<FunctionStatement *> visited;
      std::vector<FunctionStatement *> pending = {call.function};
      while (!pending.empty()) {
        FunctionStatement *function = pending.back();
        pending.pop_back();
        if (!visited.insert(function).second) {
          continue;
        }
        for (const Variable *variable : function->usedGlobals) {
          if (variable->globalIndex >= call.declaredGlobals) {
            throw CompileError(call.span, "this call can use '" + variable->name + "' before it is declared");
          }
        }
        pending.insert(pending.end(), function->calledFunctions.begin(), function->calledFunctions.end());
      }
    }
  }
};

}

void check(Program &program) {
  Checker(program).run();
}

}
