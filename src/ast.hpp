#pragma once

#include "diagnostics.hpp"
#include "types.hpp"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace trust {

struct FunctionStatement;

struct Variable {
  std::string name;
  Type type = Type::Void;
  bool isConst = false;
  bool isGlobal = false;
  bool isUsing = false;
  size_t globalIndex = 0;
  std::optional<NumericConstant> constant;
};

struct TypeNode {
  Span span;
  std::string name;
  std::vector<TypeNode> arguments;
  std::optional<uint64_t> length;
};

struct IntegerRange {
  __int128 lower = 0;
  __int128 upper = 0;
};

enum class UnaryOperator {
  Plus,
  Negate,
  Not,
  BitNot,
};

enum class BinaryOperator {
  Add,
  Subtract,
  Multiply,
  Divide,
  Remainder,
  Power,
  BitAnd,
  BitOr,
  BitXor,
  ShiftLeft,
  ShiftRight,
  ShiftRightUnsigned,
  Equal,
  NotEqual,
  Less,
  LessEqual,
  Greater,
  GreaterEqual,
};

enum class ExpressionKind {
  Number,
  Boolean,
  String,
  Identifier,
  Member,
  Unary,
  Binary,
  Logical,
  Conditional,
  Assign,
  Update,
  Call,
  Cast,
  Index,
  Array,
  New,
  Template,
};

struct Expression {
  Expression(ExpressionKind kind, Span span) : kind(kind), span(span) {}
  virtual ~Expression() = default;

  ExpressionKind kind;
  Span span;
  Type type = Type::Void;
  std::optional<NumericConstant> constant;
  std::optional<IntegerRange> naturalRange;
};

using ExpressionPointer = std::unique_ptr<Expression>;

struct NumberExpression : Expression {
  NumberExpression(Span span, NumericConstant value) : Expression(ExpressionKind::Number, span), value(value) {}

  NumericConstant value;
};

struct BooleanExpression : Expression {
  BooleanExpression(Span span, bool value) : Expression(ExpressionKind::Boolean, span), value(value) {}

  bool value;
};

struct StringExpression : Expression {
  StringExpression(Span span, std::string value)
      : Expression(ExpressionKind::String, span), value(std::move(value)) {}

  std::string value;
};

struct IdentifierExpression : Expression {
  IdentifierExpression(Span span, std::string name)
      : Expression(ExpressionKind::Identifier, span), name(std::move(name)) {}

  std::string name;
  Variable *variable = nullptr;
};

struct MemberExpression : Expression {
  MemberExpression(Span span, ExpressionPointer object, std::string property)
      : Expression(ExpressionKind::Member, span), object(std::move(object)), property(std::move(property)) {}

  ExpressionPointer object;
  std::string property;
};

struct UnaryExpression : Expression {
  UnaryExpression(Span span, UnaryOperator operation, ExpressionPointer operand)
      : Expression(ExpressionKind::Unary, span), operation(operation), operand(std::move(operand)) {}

  UnaryOperator operation;
  ExpressionPointer operand;
};

struct BinaryExpression : Expression {
  BinaryExpression(Span span, BinaryOperator operation, ExpressionPointer left, ExpressionPointer right)
      : Expression(ExpressionKind::Binary, span), operation(operation), left(std::move(left)),
        right(std::move(right)) {}

  BinaryOperator operation;
  ExpressionPointer left;
  ExpressionPointer right;
};

struct LogicalExpression : Expression {
  LogicalExpression(Span span, bool isAnd, ExpressionPointer left, ExpressionPointer right)
      : Expression(ExpressionKind::Logical, span), isAnd(isAnd), left(std::move(left)), right(std::move(right)) {}

  bool isAnd;
  ExpressionPointer left;
  ExpressionPointer right;
};

struct ConditionalExpression : Expression {
  ConditionalExpression(Span span, ExpressionPointer condition, ExpressionPointer whenTrue,
                        ExpressionPointer whenFalse)
      : Expression(ExpressionKind::Conditional, span), condition(std::move(condition)),
        whenTrue(std::move(whenTrue)), whenFalse(std::move(whenFalse)) {}

  ExpressionPointer condition;
  ExpressionPointer whenTrue;
  ExpressionPointer whenFalse;
};

struct AssignExpression : Expression {
  AssignExpression(Span span, std::optional<BinaryOperator> operation, ExpressionPointer target,
                   ExpressionPointer value)
      : Expression(ExpressionKind::Assign, span), operation(operation), target(std::move(target)),
        value(std::move(value)) {}

  std::optional<BinaryOperator> operation;
  ExpressionPointer target;
  ExpressionPointer value;
};

struct UpdateExpression : Expression {
  UpdateExpression(Span span, bool isIncrement, bool isPrefix, ExpressionPointer target)
      : Expression(ExpressionKind::Update, span), isIncrement(isIncrement), isPrefix(isPrefix),
        target(std::move(target)) {}

  bool isIncrement;
  bool isPrefix;
  ExpressionPointer target;
};

struct IndexExpression : Expression {
  IndexExpression(Span span, ExpressionPointer object, ExpressionPointer index)
      : Expression(ExpressionKind::Index, span), object(std::move(object)), index(std::move(index)) {}

  ExpressionPointer object;
  ExpressionPointer index;
};

struct ArrayExpression : Expression {
  ArrayExpression(Span span, std::vector<ExpressionPointer> elements)
      : Expression(ExpressionKind::Array, span), elements(std::move(elements)) {}

  std::vector<ExpressionPointer> elements;
};

struct NewExpression : Expression {
  NewExpression(Span span, TypeNode typeNode, std::vector<ExpressionPointer> arguments)
      : Expression(ExpressionKind::New, span), typeNode(std::move(typeNode)), arguments(std::move(arguments)) {}

  TypeNode typeNode;
  std::vector<ExpressionPointer> arguments;
};

struct TemplateExpression : Expression {
  explicit TemplateExpression(Span span) : Expression(ExpressionKind::Template, span) {}

  std::vector<ExpressionPointer> parts;
};

enum class CallKind {
  Unresolved,
  Function,
  ConsoleLog,
  Builtin,
};

enum class Builtin {
  None,
  Free,
  CreateArena,
  ResetArena,
  GetAllocator,
  SetAllocator,
  ToString,
  ToNumber,
  Slice,
  IndexOf,
  Includes,
  StartsWith,
  EndsWith,
  Trim,
  Split,
  Replace,
  CharCodeAt,
  Push,
  Pop,
  View,
  Join,
};

struct CallExpression : Expression {
  CallExpression(Span span, ExpressionPointer callee, std::vector<ExpressionPointer> arguments)
      : Expression(ExpressionKind::Call, span), callee(std::move(callee)), arguments(std::move(arguments)) {}

  ExpressionPointer callee;
  std::vector<ExpressionPointer> arguments;
  CallKind callKind = CallKind::Unresolved;
  Builtin builtin = Builtin::None;
  FunctionStatement *function = nullptr;
};

struct CastExpression : Expression {
  CastExpression(Span span, Type target, ExpressionPointer operand)
      : Expression(ExpressionKind::Cast, span), operand(std::move(operand)) {
    type = target;
  }

  ExpressionPointer operand;
};

enum class StatementKind {
  Empty,
  Expression,
  Variable,
  Function,
  Block,
  If,
  While,
  DoWhile,
  For,
  ForOf,
  Defer,
  Return,
  Break,
  Continue,
};

struct Statement {
  Statement(StatementKind kind, Span span) : kind(kind), span(span) {}
  virtual ~Statement() = default;

  StatementKind kind;
  Span span;
};

using StatementPointer = std::unique_ptr<Statement>;

struct ExpressionStatement : Statement {
  ExpressionStatement(Span span, ExpressionPointer expression)
      : Statement(StatementKind::Expression, span), expression(std::move(expression)) {}

  ExpressionPointer expression;
};

struct Declarator {
  Span span;
  std::string name;
  std::optional<TypeNode> annotation;
  ExpressionPointer initializer;
  Variable *variable = nullptr;
};

struct VariableStatement : Statement {
  VariableStatement(Span span, bool isConst) : Statement(StatementKind::Variable, span), isConst(isConst) {}

  bool isConst;
  bool isUsing = false;
  std::vector<Declarator> declarators;
};

struct BlockStatement : Statement {
  explicit BlockStatement(Span span) : Statement(StatementKind::Block, span) {}

  std::vector<StatementPointer> statements;
};

struct Parameter {
  Span span;
  std::string name;
  TypeNode typeNode;
  Type type = Type::Void;
  Variable *variable = nullptr;
};

enum class CheckState {
  Pending,
  Active,
  Done,
};

struct FunctionStatement : Statement {
  explicit FunctionStatement(Span span) : Statement(StatementKind::Function, span) {}

  std::string name;
  std::vector<Parameter> parameters;
  std::optional<TypeNode> returnTypeNode;
  std::optional<Type> returnType;
  std::unique_ptr<BlockStatement> body;
  CheckState state = CheckState::Pending;
  std::set<Variable *> usedGlobals;
  std::set<FunctionStatement *> calledFunctions;
};

struct IfStatement : Statement {
  explicit IfStatement(Span span) : Statement(StatementKind::If, span) {}

  ExpressionPointer condition;
  StatementPointer whenTrue;
  StatementPointer whenFalse;
};

struct WhileStatement : Statement {
  WhileStatement(StatementKind kind, Span span) : Statement(kind, span) {}

  ExpressionPointer condition;
  StatementPointer body;
};

struct ForStatement : Statement {
  explicit ForStatement(Span span) : Statement(StatementKind::For, span) {}

  StatementPointer initializer;
  ExpressionPointer condition;
  ExpressionPointer update;
  StatementPointer body;
};

struct ForOfStatement : Statement {
  explicit ForOfStatement(Span span) : Statement(StatementKind::ForOf, span) {}

  bool isConst = false;
  Span nameSpan;
  std::string name;
  ExpressionPointer iterable;
  StatementPointer body;
  Variable *variable = nullptr;
};

struct DeferStatement : Statement {
  explicit DeferStatement(Span span) : Statement(StatementKind::Defer, span) {}

  StatementPointer body;
};

struct ReturnStatement : Statement {
  explicit ReturnStatement(Span span) : Statement(StatementKind::Return, span) {}

  ExpressionPointer value;
};

struct Program {
  std::vector<StatementPointer> statements;
  std::vector<std::unique_ptr<Variable>> variables;
  std::vector<FunctionStatement *> functions;
};

}
