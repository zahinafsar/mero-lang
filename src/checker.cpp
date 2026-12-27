#include "checker.hpp"

#include <algorithm>
#include <limits>
#include <unordered_map>

namespace trust {

namespace {

struct Symbol {
  Variable *variable = nullptr;
  FunctionStatement *function = nullptr;
};

struct Scope {
  Scope *parent = nullptr;
  std::unordered_map<std::string, Symbol> symbols;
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

void coerce(ExpressionPointer &expression, Type target);

void coerceArray(ArrayExpression &array, Type target) {
  if (target.kind == TypeKind::FixedArray && array.elements.size() != target.length) {
    throw CompileError(array.span, "'" + typeName(target) + "' needs exactly " + std::to_string(target.length) +
                                       " values but got " + std::to_string(array.elements.size()));
  }
  for (ExpressionPointer &element : array.elements) {
    coerce(element, *target.element);
  }
  array.type = target;
}

void coerce(ExpressionPointer &expression, Type target) {
  Type source = expression->type;
  if (source == target) {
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
  if (expression.kind != ExpressionKind::Call) {
    return false;
  }
  Builtin builtin = static_cast<const CallExpression &>(expression).builtin;
  return builtin == Builtin::Slice || builtin == Builtin::Trim || builtin == Builtin::View;
}

bool containsBreak(const Statement &statement) {
  if (statement.kind == StatementKind::Break) {
    return true;
  }
  if (statement.kind == StatementKind::Block) {
    for (const StatementPointer &child : static_cast<const BlockStatement &>(statement).statements) {
      if (containsBreak(*child)) {
        return true;
      }
    }
  }
  if (statement.kind == StatementKind::If) {
    const auto &branch = static_cast<const IfStatement &>(statement);
    return containsBreak(*branch.whenTrue) || (branch.whenFalse && containsBreak(*branch.whenFalse));
  }
  return false;
}

bool isAlwaysTrue(const Expression &condition) {
  return condition.kind == ExpressionKind::Boolean && static_cast<const BooleanExpression &>(condition).value;
}

bool neverCompletes(const Statement &statement) {
  if (statement.kind == StatementKind::Return) {
    return true;
  }
  if (statement.kind == StatementKind::Block) {
    for (const StatementPointer &child : static_cast<const BlockStatement &>(statement).statements) {
      if (neverCompletes(*child)) {
        return true;
      }
    }
    return false;
  }
  if (statement.kind == StatementKind::If) {
    const auto &branch = static_cast<const IfStatement &>(statement);
    return branch.whenFalse && neverCompletes(*branch.whenTrue) && neverCompletes(*branch.whenFalse);
  }
  if (statement.kind == StatementKind::While || statement.kind == StatementKind::DoWhile) {
    const auto &loop = static_cast<const WhileStatement &>(statement);
    return isAlwaysTrue(*loop.condition) && !containsBreak(*loop.body);
  }
  if (statement.kind == StatementKind::For) {
    const auto &loop = static_cast<const ForStatement &>(statement);
    return (!loop.condition || isAlwaysTrue(*loop.condition)) && !containsBreak(*loop.body);
  }
  return false;
}

class Checker {
public:
  explicit Checker(Program &program) : program(program) {}

  void run() {
    scope = &root;
    for (const StatementPointer &statement : program.statements) {
      if (statement->kind == StatementKind::Function) {
        auto *function = static_cast<FunctionStatement *>(statement.get());
        declare(function->span, function->name).function = function;
        for (Parameter &parameter : function->parameters) {
          parameter.type = resolveType(parameter.typeNode);
        }
        if (function->returnTypeNode) {
          function->returnType = resolveType(*function->returnTypeNode);
        }
        program.functions.push_back(function);
      }
    }
    reserveVariables(program.statements);
    for (const StatementPointer &statement : program.statements) {
      if (statement->kind != StatementKind::Function) {
        checkStatement(*statement);
      }
    }
    for (FunctionStatement *function : program.functions) {
      checkFunction(*function);
    }
    checkInitializationOrder();
  }

private:
  Program &program;
  Scope root;
  Scope *scope = nullptr;
  FunctionStatement *currentFunction = nullptr;
  std::vector<ReturnStatement *> *currentReturns = nullptr;
  int loopDepth = 0;
  bool insideDefer = false;
  size_t declaredGlobals = 0;
  std::vector<TopLevelCall> topLevelCalls;

  static Type resolveType(const TypeNode &node) {
    if (node.length) {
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
      if (node.arguments.size() != 2 || !node.arguments[1].length) {
        throw CompileError(node.span, "'FixedArray' needs an element type and a length, such as FixedArray<number, 4>");
      }
      Type type = sequenceOf(TypeKind::FixedArray, resolveElement(node.arguments[0]), *node.arguments[1].length);
      if (storageSize(type) > 1024 * 1024) {
        throw CompileError(node.span, "a FixedArray can take up at most 1 MB, use new Array<...>(length) instead");
      }
      return type;
    }
    std::optional<Type> type = typeFromName(node.name);
    if (!type) {
      throw CompileError(node.span, "type '" + node.name + "' is not supported yet");
    }
    if (!node.arguments.empty()) {
      throw CompileError(node.span, "'" + node.name + "' does not take type arguments");
    }
    return *type;
  }

  static Type resolveElement(const TypeNode &node) {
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

  void reserveDeclarators(const VariableStatement &statement) {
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
    program.variables.push_back(std::move(variable));
    return program.variables.back().get();
  }

  void checkFunction(FunctionStatement &function) {
    if (function.state == CheckState::Done) {
      return;
    }
    function.state = CheckState::Active;

    Scope functionScope;
    functionScope.parent = &root;
    std::vector<ReturnStatement *> returns;

    Scope *previousScope = scope;
    FunctionStatement *previousFunction = currentFunction;
    std::vector<ReturnStatement *> *previousReturns = currentReturns;
    int previousLoopDepth = loopDepth;
    scope = &functionScope;
    currentFunction = &function;
    currentReturns = &returns;
    loopDepth = 0;

    for (Parameter &parameter : function.parameters) {
      if (parameter.type == Type::Void) {
        throw CompileError(parameter.span, "a parameter cannot have type 'void'");
      }
      parameter.variable = createVariable(parameter.name, parameter.type, false);
      declare(parameter.span, parameter.name).variable = parameter.variable;
    }
    reserveVariables(function.body->statements);
    for (StatementPointer &statement : function.body->statements) {
      checkStatement(*statement);
    }

    scope = previousScope;
    currentFunction = previousFunction;
    currentReturns = previousReturns;
    loopDepth = previousLoopDepth;

    if (!function.returnType) {
      function.returnType = inferReturnType(returns);
    }
    for (ReturnStatement *statement : returns) {
      checkReturnValue(*statement, *function.returnType);
    }
    if (*function.returnType != Type::Void && !neverCompletes(*function.body)) {
      throw CompileError(function.span, "'" + function.name + "' must return a " +
                                            typeName(*function.returnType) + " on every path");
    }
    function.state = CheckState::Done;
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

  static void checkReturnValue(ReturnStatement &statement, Type returnType) {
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

  void checkStatement(Statement &statement) {
    switch (statement.kind) {
    case StatementKind::Empty:
      return;
    case StatementKind::Expression:
      checkExpression(static_cast<ExpressionStatement &>(statement).expression);
      return;
    case StatementKind::Variable:
      checkVariables(static_cast<VariableStatement &>(statement));
      return;
    case StatementKind::Function:
      throw CompileError(statement.span, "functions inside functions or blocks are not supported yet");
    case StatementKind::Block:
      checkBlock(static_cast<BlockStatement &>(statement));
      return;
    case StatementKind::If: {
      auto &branch = static_cast<IfStatement &>(statement);
      checkCondition(branch.condition);
      checkStatement(*branch.whenTrue);
      if (branch.whenFalse) {
        checkStatement(*branch.whenFalse);
      }
      return;
    }
    case StatementKind::While:
    case StatementKind::DoWhile: {
      auto &loop = static_cast<WhileStatement &>(statement);
      checkCondition(loop.condition);
      loopDepth++;
      checkStatement(*loop.body);
      loopDepth--;
      return;
    }
    case StatementKind::For:
      checkFor(static_cast<ForStatement &>(statement));
      return;
    case StatementKind::ForOf:
      checkForOf(static_cast<ForOfStatement &>(statement));
      return;
    case StatementKind::Defer: {
      int previousLoopDepth = loopDepth;
      bool wasInsideDefer = insideDefer;
      loopDepth = 0;
      insideDefer = true;
      checkStatement(*static_cast<DeferStatement &>(statement).body);
      loopDepth = previousLoopDepth;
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
        checkExpression(result.value);
        checkReturnedMemory(*result.value);
      }
      currentReturns->push_back(&result);
      return;
    }
    case StatementKind::Break:
    case StatementKind::Continue:
      if (loopDepth == 0) {
        throw CompileError(statement.span, "this is only allowed inside a loop");
      }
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
    if (type != Type::String && type != Type::Allocator && type.kind != TypeKind::Array) {
      throw CompileError(expression.span, "only strings, arrays and arenas can be freed, not '" + typeName(type) + "'");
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
    loopDepth++;
    checkStatement(*loop.body);
    loopDepth--;
    scope = loopScope.parent;
  }

  void checkVariables(VariableStatement &statement) {
    for (Declarator &declarator : statement.declarators) {
      std::optional<Type> annotation;
      if (declarator.annotation) {
        annotation = resolveType(*declarator.annotation);
      }
      Type type = checkExpression(declarator.initializer);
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
      Variable *variable = createVariable(declarator.name, type, statement.isConst);
      variable->isUsing = statement.isUsing;
      if (statement.isConst) {
        variable->constant = declarator.initializer->constant;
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

  void checkBlock(BlockStatement &block) {
    Scope blockScope;
    blockScope.parent = scope;
    scope = &blockScope;
    reserveVariables(block.statements);
    for (StatementPointer &statement : block.statements) {
      checkStatement(*statement);
    }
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
    if (loop.condition) {
      checkCondition(loop.condition);
    }
    if (loop.update) {
      checkExpression(loop.update);
    }
    loopDepth++;
    checkStatement(*loop.body);
    loopDepth--;
    scope = loopScope.parent;
  }

  void checkCondition(ExpressionPointer &condition) {
    if (checkExpression(condition) == Type::Void) {
      throw CompileError(condition->span, "a void value cannot be used as a condition");
    }
  }

  Type checkExpression(ExpressionPointer &expression) {
    expression->type = resolve(expression);
    return expression->type;
  }

  Type resolve(ExpressionPointer &expression) {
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
      return resolveMember(static_cast<MemberExpression &>(*expression));
    case ExpressionKind::Index:
      return resolveIndex(static_cast<IndexExpression &>(*expression));
    case ExpressionKind::Array:
      return resolveArray(static_cast<ArrayExpression &>(*expression));
    case ExpressionKind::New:
      return resolveNew(static_cast<NewExpression &>(*expression));
    case ExpressionKind::Template:
      for (ExpressionPointer &part : static_cast<TemplateExpression &>(*expression).parts) {
        checkExpression(part);
        requireText(*part);
      }
      return Type::String;
    case ExpressionKind::Unary:
      return resolveUnary(static_cast<UnaryExpression &>(*expression));
    case ExpressionKind::Binary:
      return resolveBinary(static_cast<BinaryExpression &>(*expression));
    case ExpressionKind::Logical: {
      auto &logical = static_cast<LogicalExpression &>(*expression);
      checkCondition(logical.left);
      checkCondition(logical.right);
      return unify(logical.left, logical.right, logical.span);
    }
    case ExpressionKind::Conditional: {
      auto &conditional = static_cast<ConditionalExpression &>(*expression);
      checkCondition(conditional.condition);
      checkExpression(conditional.whenTrue);
      checkExpression(conditional.whenFalse);
      return unify(conditional.whenTrue, conditional.whenFalse, conditional.span);
    }
    case ExpressionKind::Assign:
      return resolveAssign(static_cast<AssignExpression &>(*expression));
    case ExpressionKind::Update: {
      auto &update = static_cast<UpdateExpression &>(*expression);
      Type type = resolveTarget(*update.target);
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
      throw CompileError(identifier.span, "cannot find '" + identifier.name + "'");
    }
    if (symbol->function != nullptr) {
      throw CompileError(identifier.span, "using a function as a value is not supported yet");
    }
    if (symbol->variable == nullptr) {
      std::string message = "'" + identifier.name + "' is used before it is declared";
      if (currentFunction != nullptr && !currentFunction->returnType) {
        message += ", adding a return type to '" + currentFunction->name + "' may fix this";
      }
      throw CompileError(identifier.span, message);
    }
    identifier.variable = symbol->variable;
    if (symbol->variable->isGlobal && currentFunction != nullptr) {
      currentFunction->usedGlobals.insert(symbol->variable);
    }
    return symbol->variable->type;
  }

  static void requireText(const Expression &expression) {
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
    return lookup(name) == nullptr && name != "NaN" && name != "Infinity";
  }

  Type resolveMember(MemberExpression &member) {
    if (isMissing(*member.object)) {
      throw CompileError(member.span, "properties are not supported yet");
    }
    Type type = checkExpression(member.object);
    if (!isSequence(type) && type != Type::String) {
      throw CompileError(member.span, "properties are not supported yet");
    }
    if (member.property != "length") {
      throw CompileError(member.span, "'" + member.property + "' on '" + typeName(type) + "' is not supported yet");
    }
    member.naturalRange = IntegerRange{0, maximumLength};
    return Type::Number;
  }

  void checkPosition(ExpressionPointer &position, const std::string &purpose, bool mustBeWhole) {
    Type type = checkExpression(position);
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

  Type resolveArray(ArrayExpression &array) {
    for (ExpressionPointer &element : array.elements) {
      if (checkExpression(element) == Type::Void) {
        throw CompileError(element->span, "an array cannot hold 'void'");
      }
    }
    if (array.elements.empty()) {
      return sequenceOf(TypeKind::Array, Type::Void);
    }
    Type element = commonElementType(array.elements);
    for (ExpressionPointer &value : array.elements) {
      coerce(value, element);
    }
    return sequenceOf(TypeKind::Array, element);
  }

  static bool hasDefault(Type type) {
    return isText(type) || (type.kind == TypeKind::FixedArray && hasDefault(*type.element));
  }

  Type resolveNew(NewExpression &expression) {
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

  Type resolveTarget(Expression &target) {
    if (target.kind == ExpressionKind::Index) {
      auto &index = static_cast<IndexExpression &>(target);
      target.type = resolveIndex(index);
      if (index.object->type == Type::String) {
        throw CompileError(target.span, "the characters of a string cannot be changed");
      }
      return target.type;
    }
    auto &identifier = static_cast<IdentifierExpression &>(target);
    identifier.type = resolveIdentifier(identifier);
    if (identifier.variable == nullptr) {
      throw CompileError(target.span, "'" + identifier.name + "' cannot be changed");
    }
    if (identifier.variable->isConst) {
      throw CompileError(target.span, "'" + identifier.name + "' is a const and cannot be changed");
    }
    return identifier.type;
  }

  Type resolveUnary(UnaryExpression &unary) {
    if (unary.operation == UnaryOperator::Not) {
      checkCondition(unary.operand);
      return Type::Boolean;
    }
    Type type = checkExpression(unary.operand);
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
    bool hasString = binary.left->type == Type::String || binary.right->type == Type::String;
    bool hasVoid = binary.left->type == Type::Void || binary.right->type == Type::Void;
    if (binary.operation == BinaryOperator::Add && hasString && !hasVoid) {
      requireText(*binary.left);
      requireText(*binary.right);
      return Type::String;
    }
    Type type = unify(binary.left, binary.right, binary.span);
    if (binary.operation == BinaryOperator::Equal || binary.operation == BinaryOperator::NotEqual) {
      if (type == Type::Void) {
        throw CompileError(binary.span, "void values cannot be compared");
      }
      if (type.kind == TypeKind::Slice || type.kind == TypeKind::FixedArray) {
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
    Type type = resolveTarget(*assign.target);
    checkExpression(assign.value);
    if (type == Type::String && assign.operation == BinaryOperator::Add && assign.value->type != Type::Void) {
      requireText(*assign.value);
      return type;
    }
    coerce(assign.value, type);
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
    if (call.callee->kind == ExpressionKind::Member) {
      return resolveMethod(call);
    }
    if (call.callee->kind != ExpressionKind::Identifier) {
      throw CompileError(call.callee->span, "this cannot be called yet");
    }
    const std::string name = static_cast<IdentifierExpression &>(*call.callee).name;
    const Symbol *symbol = lookup(name);
    if (symbol == nullptr) {
      if (std::optional<Type> result = resolveBuiltin(call, name)) {
        return *result;
      }
      return resolveConversion(expression, name);
    }
    if (symbol->function == nullptr) {
      throw CompileError(call.span, "'" + name + "' is not a function");
    }
    return resolveFunctionCall(call, *symbol->function);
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
    checkExpression(argument);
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
      requireText(*call.arguments[0]);
      return useBuiltin(call, Builtin::ToString, Type::String);
    }
    return std::nullopt;
  }

  Type resolveMethod(CallExpression &call) {
    auto &member = static_cast<MemberExpression &>(*call.callee);
    if (isMissing(*member.object)) {
      throw CompileError(member.span, "this cannot be called yet");
    }
    Type type = checkExpression(member.object);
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
    if (name == "push" && isGrowable) {
      if (arguments.empty()) {
        throw CompileError(call.span, "'push' needs at least one value");
      }
      for (ExpressionPointer &argument : arguments) {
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
      if (type.kind == TypeKind::FixedArray && kind != ExpressionKind::Identifier && kind != ExpressionKind::Index) {
        throw CompileError(call.span, "store this FixedArray in a variable before taking a view of it");
      }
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
    Type source = checkExpression(operand);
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
    if (call.arguments.size() != function.parameters.size()) {
      throw CompileError(call.span, "'" + function.name + "' takes " +
                                        std::to_string(function.parameters.size()) + " arguments but got " +
                                        std::to_string(call.arguments.size()));
    }
    for (size_t index = 0; index < call.arguments.size(); index++) {
      checkExpression(call.arguments[index]);
      coerce(call.arguments[index], function.parameters[index].type);
    }
    if (currentFunction != nullptr) {
      currentFunction->calledFunctions.insert(&function);
    } else {
      topLevelCalls.push_back({&function, declaredGlobals, call.span});
    }
    if (!function.returnType) {
      if (function.state == CheckState::Active) {
        throw CompileError(call.span, "'" + function.name + "' calls itself, so it needs a return type");
      }
      checkFunction(function);
    }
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
