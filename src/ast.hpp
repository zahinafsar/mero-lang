#pragma once

#include "diagnostics.hpp"
#include "types.hpp"

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace mero {

struct Variable {
  std::string name;
  Type type = Type::Void;
  bool isConst = false;
  bool isGlobal = false;
  bool isUsing = false;
  bool isCaught = false;
  size_t globalIndex = 0;
  std::optional<NumericConstant> constant;
  FunctionStatement *owner = nullptr;
  FunctionStatement *function = nullptr;
  size_t sequence = 0;
  int keptUses = 0;
  int uses = 0;
  int borrowedUses = 0;
  bool isMutated = false;
  bool isBoxed = false;
  bool isHoisted = false;
  bool lacksInitializer = false;
  Span span;
  bool isDeclared = false;
  bool isLocal = false;
  bool isOwner = false;
  int readUses = 0;
  std::vector<FunctionStatement *> receivers;
};

enum class TypeNodeKind {
  Named,
  Length,
  Function,
  Object,
  Union,
  Literal,
  Tuple,
  Readonly,
  Intersection,
  KeyOf,
  Access,
  Mapped,
  Conditional,
  Infer,
  Template,
  TypeOf,
};

struct TypeMember;

struct TypeNode {
  TypeNodeKind kind = TypeNodeKind::Named;
  Span span;
  std::string name;
  std::vector<TypeNode> arguments;
  uint64_t length = 0;
  Type literal = Type::Void;
  std::vector<TypeMember> members;
  std::vector<std::string> texts;
  int readonlyChange = 0;
  int optionalChange = 0;
};

struct TypeMember {
  Span span;
  std::string name;
  TypeNode type;
  bool isMethod = false;
  bool isOptional = false;
  bool isReadonly = false;
};

using Bindings = std::shared_ptr<const std::map<std::string, Type>>;

struct Statement;

struct TypeParameter {
  Span span;
  std::string name;
  std::optional<TypeNode> constraint;
  std::optional<TypeNode> fallback;
};

struct Blueprint {
  std::vector<TypeParameter> parameters;
  std::function<std::unique_ptr<Statement>()> create;
  std::vector<std::pair<std::vector<Type>, Statement *>> instances;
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

enum class LogicalOperator {
  And,
  Or,
  Coalesce,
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
  Object,
  Function,
  Spread,
  Comma,
  Null,
  TypeOf,
  InstanceOf,
  In,
  NonNull,
  Chain,
  As,
  Yield,
  Await,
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
  FunctionStatement *function = nullptr;
  bool isCallback = false;
};

struct MemberExpression : Expression {
  MemberExpression(Span span, ExpressionPointer object, std::string property)
      : Expression(ExpressionKind::Member, span), object(std::move(object)), property(std::move(property)) {}

  ExpressionPointer object;
  std::string property;
  std::optional<Span> indexSpan;
  bool isOptional = false;
  FunctionStatement *getter = nullptr;
  FunctionStatement *setter = nullptr;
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
  bool isLoose = false;
  ExpressionPointer left;
  ExpressionPointer right;
};

struct LogicalExpression : Expression {
  LogicalExpression(Span span, LogicalOperator operation, ExpressionPointer left, ExpressionPointer right)
      : Expression(ExpressionKind::Logical, span), operation(operation), left(std::move(left)),
        right(std::move(right)) {}

  LogicalOperator operation;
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
  std::optional<LogicalOperator> logical;
  std::optional<Type> narrowed;
  ExpressionPointer target;
  ExpressionPointer value;
};

struct UpdateExpression : Expression {
  UpdateExpression(Span span, bool isIncrement, bool isPrefix, ExpressionPointer target)
      : Expression(ExpressionKind::Update, span), isIncrement(isIncrement), isPrefix(isPrefix),
        target(std::move(target)) {}

  bool isIncrement;
  bool isPrefix;
  std::optional<Type> narrowed;
  ExpressionPointer target;
};

struct IndexExpression : Expression {
  IndexExpression(Span span, ExpressionPointer object, ExpressionPointer index)
      : Expression(ExpressionKind::Index, span), object(std::move(object)), index(std::move(index)) {}

  ExpressionPointer object;
  ExpressionPointer index;
  bool isOptional = false;
};

struct ArrayExpression : Expression {
  ArrayExpression(Span span, std::vector<ExpressionPointer> elements)
      : Expression(ExpressionKind::Array, span), elements(std::move(elements)) {}

  std::vector<ExpressionPointer> elements;
  bool isTemporary = false;
  bool isReversed = false;
};

struct NewExpression : Expression {
  NewExpression(Span span, TypeNode typeNode, std::vector<ExpressionPointer> arguments)
      : Expression(ExpressionKind::New, span), typeNode(std::move(typeNode)), arguments(std::move(arguments)) {}

  TypeNode typeNode;
  std::vector<ExpressionPointer> arguments;
  size_t provided = 0;
  bool isCached = false;
};

struct TemplateExpression : Expression {
  explicit TemplateExpression(Span span) : Expression(ExpressionKind::Template, span) {}

  std::vector<ExpressionPointer> parts;
};

struct ObjectEntry {
  Span span;
  std::string name;
  ExpressionPointer value;
  ExpressionPointer key;
  bool isSpread = false;
  std::set<std::string> excluded;
};

struct ObjectExpression : Expression {
  explicit ObjectExpression(Span span) : Expression(ExpressionKind::Object, span) {}

  std::vector<ObjectEntry> entries;
};

struct SpreadExpression : Expression {
  SpreadExpression(Span span, ExpressionPointer operand)
      : Expression(ExpressionKind::Spread, span), operand(std::move(operand)) {}

  ExpressionPointer operand;
};

struct CommaExpression : Expression {
  CommaExpression(Span span, ExpressionPointer left, ExpressionPointer right)
      : Expression(ExpressionKind::Comma, span), left(std::move(left)), right(std::move(right)) {}

  ExpressionPointer left;
  ExpressionPointer right;
};

struct FunctionExpression : Expression {
  FunctionExpression(Span span, std::unique_ptr<FunctionStatement> function);
  ~FunctionExpression() override;

  std::unique_ptr<FunctionStatement> function;
  bool isCallback = false;
};

enum class CallKind {
  Unresolved,
  Function,
  ConsoleLog,
  Builtin,
  Value,
  Method,
  Interface,
  SuperMethod,
  SuperConstructor,
};

struct Statement;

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
  CopyErrorText,
  ErrorPlace,
  HashValue,
  SameValue,
  PlainKey,
  ResumeGenerator,
  CloseGenerator,
  DestroyGenerator,
  TaskOf,
  AddressOf,
  ParkTask,
  PointerCast,
  PointerOffset,
  PointerText,
  PointerView,
  PointerCopy,
  Map,
  Filter,
  ForEach,
  Reduce,
  Some,
  Every,
  FindIndex,
  Sort,
};

struct CallExpression : Expression {
  CallExpression(Span span, ExpressionPointer callee, std::vector<ExpressionPointer> arguments)
      : Expression(ExpressionKind::Call, span), callee(std::move(callee)), arguments(std::move(arguments)) {}

  ExpressionPointer callee;
  std::vector<ExpressionPointer> arguments;
  CallKind callKind = CallKind::Unresolved;
  Builtin builtin = Builtin::None;
  FunctionStatement *function = nullptr;
  size_t provided = 0;
  bool isOptional = false;
  bool isFresh = false;
  bool isError = false;
  const FunctionStatement *overload = nullptr;
  std::vector<TypeNode> typeArguments;
};

struct CastExpression : Expression {
  CastExpression(Span span, Type target, ExpressionPointer operand)
      : Expression(ExpressionKind::Cast, span), operand(std::move(operand)) {
    type = target;
  }

  ExpressionPointer operand;
  bool isAssertion = false;
};

struct YieldExpression : Expression {
  YieldExpression(Span span, ExpressionPointer operand)
      : Expression(ExpressionKind::Yield, span), operand(std::move(operand)) {}

  ExpressionPointer operand;
  bool isDelegate = false;
  bool isUsed = true;
  std::shared_ptr<Statement> loop;
};

struct AwaitExpression : Expression {
  AwaitExpression(Span span, ExpressionPointer operand)
      : Expression(ExpressionKind::Await, span), operand(std::move(operand)) {}

  ExpressionPointer operand;
  bool isFresh = false;
};

struct AsExpression : Expression {
  AsExpression(Span span, ExpressionPointer operand) : Expression(ExpressionKind::As, span), operand(std::move(operand)) {}

  ExpressionPointer operand;
  TypeNode target;
  bool isConst = false;
  bool isSatisfies = false;
};

struct TypeOfExpression : Expression {
  TypeOfExpression(Span span, ExpressionPointer operand)
      : Expression(ExpressionKind::TypeOf, span), operand(std::move(operand)) {}

  ExpressionPointer operand;
};

struct TestExpression : Expression {
  TestExpression(ExpressionKind kind, Span span, ExpressionPointer left, ExpressionPointer right)
      : Expression(kind, span), left(std::move(left)), right(std::move(right)) {}

  std::string property;
  const ClassStatement *declaration = nullptr;
  bool wantsArray = false;
  Type wanted = Type::Void;
  ExpressionPointer left;
  ExpressionPointer right;
};

struct NonNullExpression : Expression {
  NonNullExpression(Span span, ExpressionPointer operand)
      : Expression(ExpressionKind::NonNull, span), operand(std::move(operand)) {}

  bool isGuard = false;
  ExpressionPointer operand;
};

struct ChainExpression : Expression {
  ChainExpression(Span span, ExpressionPointer operand)
      : Expression(ExpressionKind::Chain, span), operand(std::move(operand)) {}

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
  Class,
  TypeDeclaration,
  Enum,
  Switch,
  Label,
  Throw,
  Try,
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
  bool isTemporary = false;
};

struct VariableStatement : Statement {
  VariableStatement(Span span, bool isConst) : Statement(StatementKind::Variable, span), isConst(isConst) {}

  bool isConst;
  bool isUsing = false;
  bool isHoisted = false;
  std::vector<Declarator> declarators;
};

struct BlockStatement : Statement {
  explicit BlockStatement(Span span) : Statement(StatementKind::Block, span) {}

  std::vector<StatementPointer> statements;
};

struct Parameter {
  Span span;
  std::string name;
  std::optional<TypeNode> typeNode;
  Type type = Type::Void;
  Variable *variable = nullptr;
  ExpressionPointer defaultValue;
  bool isRest = false;
  bool isProperty = false;
  bool isReadonly = false;
  bool isBorrowed = false;
  Access access = Access::Public;
};

enum class CheckState {
  Pending,
  Active,
  Done,
};

enum class FunctionKind {
  Declaration,
  Closure,
  Method,
  Constructor,
  Initializer,
};

struct ReturnStatement;

struct FunctionStatement : Statement {
  explicit FunctionStatement(Span span) : Statement(StatementKind::Function, span), nameSpan(span) {}

  std::string name;
  Span nameSpan;
  std::shared_ptr<Blueprint> generic;
  Bindings bindings;
  std::vector<Parameter> parameters;
  std::optional<TypeNode> returnTypeNode;
  std::optional<Type> returnType;
  std::unique_ptr<BlockStatement> body;
  CheckState state = CheckState::Pending;
  std::set<Variable *> usedGlobals;
  std::set<FunctionStatement *> calledFunctions;
  std::set<FunctionStatement *> throwingCalls;
  FunctionKind kind = FunctionKind::Declaration;
  FunctionStatement *parent = nullptr;
  ClassStatement *owner = nullptr;
  Variable *thisVariable = nullptr;
  std::vector<Variable *> captures;
  std::vector<Variable *> hoisted;
  std::set<FunctionStatement *> usedClosures;
  std::vector<FunctionStatement *> overriders;
  FunctionStatement *overridden = nullptr;
  size_t slot = 0;
  Access access = Access::Public;
  bool isAbstract = false;
  bool isStatic = false;
  bool isExpressionBody = false;
  bool isPrepared = false;
  bool isSignature = false;
  bool isNative = false;
  bool isForeign = false;
  bool isVariadic = false;
  bool returnsView = false;
  bool returnsFirst = false;
  bool keepsFirst = false;
  bool consumesElements = false;
  bool flattens = false;
  size_t keepsFrom = SIZE_MAX;
  bool keepsElements = false;
  bool freesTotals = false;
  std::vector<const ReturnStatement *> returned;
  bool isGenerator = false;
  bool isAsync = false;
  std::vector<std::unique_ptr<FunctionStatement>> overloads;
  Type generatorType = Type::Void;
  Type yieldType = Type::Void;
  Type resultType = Type::Undefined;
  Type sentType = Type::Undefined;
  std::vector<YieldExpression *> yields;
  bool takesCount = false;
  bool isKept = false;
  bool isValue = false;
  bool throws = false;
  bool callsValues = false;
  bool isBroken = false;

  bool isInstance() const {
    return kind == FunctionKind::Method || kind == FunctionKind::Constructor || kind == FunctionKind::Initializer;
  }
};

struct ClassField {
  Span span;
  std::string name;
  std::optional<TypeNode> typeNode;
  ExpressionPointer initializer;
  Type type = Type::Void;
  Access access = Access::Public;
  bool isReadonly = false;
  bool isStatic = false;
  bool isOptional = false;
  const ClassStatement *owner = nullptr;
  Variable *variable = nullptr;
};

struct ClassStatement : Statement {
  explicit ClassStatement(Span span) : Statement(StatementKind::Class, span) {}

  std::string name;
  std::shared_ptr<Blueprint> generic;
  Bindings bindings;
  bool isAbstract = false;
  std::string baseName;
  std::vector<TypeNode> baseArguments;
  Span baseSpan;
  ClassStatement *base = nullptr;
  std::vector<TypeNode> interfaces;
  std::vector<ClassField> fields;
  std::vector<std::unique_ptr<FunctionStatement>> methods;
  std::vector<std::unique_ptr<FunctionStatement>> getters;
  std::vector<std::unique_ptr<FunctionStatement>> setters;
  std::unique_ptr<FunctionStatement> constructor;
  std::unique_ptr<FunctionStatement> initializer;
  std::vector<ClassStatement *> derived;
  std::vector<FunctionStatement *> virtuals;
  Shape *shape = nullptr;
  CheckState state = CheckState::Pending;
  bool isBroken = false;

  bool isPolymorphic() const {
    return base != nullptr || !derived.empty();
  }
};

inline bool derivesFrom(const ClassStatement *candidate, const ClassStatement *base) {
  while (candidate != nullptr) {
    if (candidate == base) {
      return true;
    }
    candidate = candidate->base;
  }
  return false;
}

struct TypeStatement : Statement {
  explicit TypeStatement(Span span) : Statement(StatementKind::TypeDeclaration, span) {}

  std::string name;
  std::shared_ptr<Blueprint> generic;
  Bindings bindings;
  TypeNode type;
  std::vector<TypeNode> bases;
  Shape *shape = nullptr;
  std::optional<Type> resolved;
  bool isForeign = false;
  bool isBroken = false;
  CheckState state = CheckState::Pending;
};

struct EnumMember {
  Span span;
  std::string name;
  ExpressionPointer value;
  int64_t number = 0;
  std::string text;
};

struct EnumStatement : Statement {
  explicit EnumStatement(Span span) : Statement(StatementKind::Enum, span) {}

  std::string name;
  std::vector<EnumMember> members;
  Enumeration enumeration;
};

struct SwitchClause {
  Span span;
  ExpressionPointer test;
  std::unique_ptr<BlockStatement> body;
};

struct SwitchStatement : Statement {
  explicit SwitchStatement(Span span) : Statement(StatementKind::Switch, span) {}

  ExpressionPointer value;
  std::vector<SwitchClause> clauses;
};

struct LabelStatement : Statement {
  explicit LabelStatement(Span span) : Statement(StatementKind::Label, span) {}

  std::string name;
  StatementPointer body;
};

struct JumpStatement : Statement {
  JumpStatement(StatementKind kind, Span span) : Statement(kind, span) {}

  std::string label;
};

inline FunctionExpression::FunctionExpression(Span span, std::unique_ptr<FunctionStatement> function)
    : Expression(ExpressionKind::Function, span), function(std::move(function)) {}

inline FunctionExpression::~FunctionExpression() = default;

struct IfStatement : Statement {
  explicit IfStatement(Span span) : Statement(StatementKind::If, span) {}

  ExpressionPointer condition;
  StatementPointer whenTrue;
  StatementPointer whenFalse;
};

struct WhileStatement : Statement {
  WhileStatement(StatementKind kind, Span span) : Statement(kind, span) {}

  std::set<std::string> assigned;
  ExpressionPointer condition;
  StatementPointer body;
};

struct ForStatement : Statement {
  explicit ForStatement(Span span) : Statement(StatementKind::For, span) {}

  std::set<std::string> assigned;
  StatementPointer initializer;
  ExpressionPointer condition;
  ExpressionPointer update;
  StatementPointer body;
};

struct ForOfStatement : Statement {
  explicit ForOfStatement(Span span) : Statement(StatementKind::ForOf, span) {}

  std::set<std::string> assigned;
  bool isConst = false;
  Span nameSpan;
  std::string name;
  ExpressionPointer iterable;
  StatementPointer body;
  Variable *variable = nullptr;
  Variable *source = nullptr;
  Variable *iterator = nullptr;
  Variable *result = nullptr;
  ExpressionPointer start;
  ExpressionPointer step;
};

struct DeferStatement : Statement {
  explicit DeferStatement(Span span) : Statement(StatementKind::Defer, span) {}

  bool isForErrors = false;
  StatementPointer body;
};

struct ReturnStatement : Statement {
  explicit ReturnStatement(Span span) : Statement(StatementKind::Return, span) {}

  ExpressionPointer value;
};

struct ThrowStatement : Statement {
  explicit ThrowStatement(Span span) : Statement(StatementKind::Throw, span) {}

  ExpressionPointer value;
};

struct TryStatement : Statement {
  explicit TryStatement(Span span) : Statement(StatementKind::Try, span) {}

  std::set<std::string> assigned;
  std::unique_ptr<BlockStatement> body;
  std::unique_ptr<BlockStatement> handler;
  std::unique_ptr<BlockStatement> finalizer;
  Span nameSpan;
  std::string name;
  std::optional<TypeNode> annotation;
  Variable *variable = nullptr;
};

struct ModuleRequest {
  Span span;
  std::string specifier;
  bool isTypeOnly = false;
  std::filesystem::path path;
  size_t file = 0;
};

struct Import {
  Span span;
  std::string name;
  std::string local;
  bool isTypeOnly = false;
  size_t request = 0;
};

struct Export {
  Span span;
  std::string name;
  std::string local;
  bool isTypeOnly = false;
  std::optional<size_t> request;
};

struct Module {
  std::vector<StatementPointer> statements;
  std::vector<ModuleRequest> requests;
  std::vector<Import> imports;
  std::vector<Export> exports;
  bool isEvaluated = true;
  bool isLibrary = false;
  bool isForeign = false;
  bool hasPattern = false;
  std::set<std::string> foreignModules;
};

struct Reference {
  Span span;
  Span target;
  std::string name;
  std::string detail;
};

enum class CompletionKind {
  Variable,
  Function,
  Field,
  Method,
  Type,
  Module,
};

struct Completion {
  std::string name;
  std::string detail;
  CompletionKind kind = CompletionKind::Variable;
};

inline const std::string completionName = "mero$complete";

struct Program {
  std::vector<std::unique_ptr<Module>> modules;
  std::vector<size_t> order;
  std::vector<StatementPointer> instances;
  std::vector<std::unique_ptr<Variable>> variables;
  std::vector<FunctionStatement *> functions;
  std::vector<ClassStatement *> classes;
  std::vector<Variable *> hoisted;
  size_t prelude = 0;
  const ClassStatement *errorClass = nullptr;
  bool valuesThrow = false;
  const Blueprint *promise = nullptr;
  bool usesThreads = false;
  bool usesSecurity = false;
  std::set<std::string> libraries;
  bool isLibraryBuild = false;
  std::vector<std::pair<std::string, const FunctionStatement *>> foreignExports;
  Type longType = Type::Number64;
  Type sizeType = Type::Unumber64;
  std::map<std::string, size_t> globals;
  std::string jsonSchema;
  std::vector<CompileError> errors;
  std::vector<CompileError> warnings;
  bool findsWarnings = false;
  bool findsReferences = false;
  std::vector<Reference> references;
  std::vector<Completion> completions;

  bool isLibrary(size_t file) const {
    return modules[file]->isLibrary;
  }
};

}
