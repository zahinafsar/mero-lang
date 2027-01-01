#include "checker.hpp"
#include "ownership.hpp"

#include "../runtime/pattern.hpp"

#include "lexer.hpp"
#include "modules.hpp"
#include "parser.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <deque>
#include <limits>
#include <map>
#include <unordered_map>

namespace mero {

namespace {

struct Symbol {
  Variable *variable = nullptr;
  FunctionStatement *function = nullptr;
  ClassStatement *declaration = nullptr;
  EnumStatement *enumeration = nullptr;
  const Symbol *alias = nullptr;
  const struct Unit *space = nullptr;
  bool isTypeOnly = false;
  bool isBroken = false;
};

struct Scope {
  Scope *parent = nullptr;
  std::unordered_map<std::string, Symbol> symbols;
};

struct Unit {
  Module *module = nullptr;
  Scope root;
  Symbol self;
  std::unordered_map<std::string, TypeStatement *> types;
  std::unordered_map<std::string, ClassStatement *> classes;
  std::unordered_map<std::string, EnumStatement *> enums;
};

struct Entity {
  const Symbol *symbol = nullptr;
  TypeStatement *type = nullptr;
  ClassStatement *declaration = nullptr;
  EnumStatement *enumeration = nullptr;
  bool isTypeOnly = false;

  bool exists() const {
    return symbol != nullptr || namesType();
  }

  bool namesType() const {
    return type != nullptr || declaration != nullptr || enumeration != nullptr;
  }

  bool isSame(const Entity &other) const {
    return symbol == other.symbol && type == other.type && declaration == other.declaration &&
           enumeration == other.enumeration;
  }
};

using Visits = std::set<std::pair<const Unit *, std::string>>;

using Path = std::pair<const Variable *, std::string>;

struct Flow {
  bool isReachable = true;
  std::set<const void *> unassigned;
  std::map<Path, Type> narrowed = {};
};

const Flow unreachable = {false, {}, {}};

Flow merge(const Flow &left, const Flow &right) {
  if (!left.isReachable) {
    return right;
  }
  if (!right.isReachable) {
    return left;
  }
  Flow result = left;
  result.unassigned.insert(right.unassigned.begin(), right.unassigned.end());
  result.narrowed.clear();
  for (const auto &[path, type] : left.narrowed) {
    auto other = right.narrowed.find(path);
    if (other != right.narrowed.end()) {
      result.narrowed[path] = unionOf({type, other->second});
    }
  }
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
  bool isProtected;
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
  bool isAwaited = false;
};

struct DeferredCall {
  FunctionStatement *function;
  Span span;
};

struct ForwardedText {
  Variable *variable;
  FunctionStatement *constructor;
  size_t index;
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

bool isPrintable(Type type) {
  for (Type member : alternativesOf(type)) {
    if (!isText(widenLiteral(member)) && member.kind != TypeKind::Enum && !isNullish(member)) {
      return false;
    }
  }
  return type != Type::Never;
}

bool isMixed(Type type) {
  return type.kind == TypeKind::Union || type.kind == TypeKind::Literal || isNullish(type) || type == Type::Never;
}

std::optional<Type> literalOf(const Expression &expression) {
  if (expression.type.kind == TypeKind::Literal || isNullish(expression.type)) {
    return expression.type;
  }
  if (expression.kind == ExpressionKind::Cast) {
    return literalOf(*static_cast<const CastExpression &>(expression).operand);
  }
  if (expression.type.kind == TypeKind::Enum) {
    return std::nullopt;
  }
  if (expression.kind == ExpressionKind::String) {
    return textLiteral(static_cast<const StringExpression &>(expression).value);
  }
  if (expression.kind == ExpressionKind::Boolean) {
    return booleanLiteral(static_cast<const BooleanExpression &>(expression).value);
  }
  if (expression.type == Type::Number && expression.constant) {
    return numberLiteral(expression.constant->value);
  }
  return std::nullopt;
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
  const auto &call = static_cast<const CallExpression &>(expression);
  if (isTextView(call) && ownsTemporary(call)) {
    return false;
  }
  if (call.function != nullptr && call.function->returnsView && call.type == Type::String) {
    return true;
  }
  Builtin builtin = call.builtin;
  return builtin == Builtin::Slice || builtin == Builtin::Trim || builtin == Builtin::View;
}

bool isFresh(const Expression &expression) {
  if (expression.kind == ExpressionKind::New) {
    return !static_cast<const NewExpression &>(expression).isCached;
  }
  if (expression.kind != ExpressionKind::Call) {
    return false;
  }
  return static_cast<const CallExpression &>(expression).isFresh;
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
  Checker(Program &program, const std::vector<SourceFile> &sources) : program(program), sources(sources) {}

  void run() {
    checkProgram();
    std::stable_sort(program.errors.begin(), program.errors.end(), isEarlier);
    std::stable_sort(program.warnings.begin(), program.warnings.end(), isEarlier);
  }

private:
  Program &program;
  const std::vector<SourceFile> &sources;
  size_t failures = 0;
  bool usesAllocator = false;

  static bool isEarlier(const CompileError &left, const CompileError &right) {
    return std::pair(left.span.file, left.span.offset) < std::pair(right.span.file, right.span.offset);
  }

  void checkProgram() {
    for (const std::unique_ptr<Module> &module : program.modules) {
      units.push_back(std::make_unique<Unit>());
      units.back()->module = module.get();
      units.back()->self.space = units.back().get();
    }
    for (size_t file : program.order) {
      declareNames(*units[file]);
    }
    for (size_t file : program.order) {
      bindImports(*units[file]);
    }
    if (failures > 0) {
      return;
    }
    for (size_t file : program.order) {
      checkExports(*units[file]);
    }
    if (failures > 0) {
      return;
    }
    if (program.globals.contains("Promise")) {
      program.promise = units[program.globals.at("Promise")]->classes.at("Promise")->generic.get();
    }
    prepareErrors();
    completeTypes();
    if (failures > 0) {
      return;
    }
    noteDeclarations();
    for (size_t file : program.order) {
      scope = &units[file]->root;
      flow.narrowed.clear();
      for (const StatementPointer &statement : units[file]->module->statements) {
        if (statement->kind == StatementKind::Function) {
          continue;
        }
        bool isDone = attempt([&]() {
          if (!finishEarly(*statement)) {
            checkStatement(*statement);
          }
        });
        if (!isDone && statement->kind == StatementKind::Variable) {
          for (const Declarator &declarator : static_cast<const VariableStatement &>(*statement).declarators) {
            scope->symbols.at(declarator.name).isBroken = true;
          }
        }
      }
    }
    size_t checkedFunctions = 0;
    size_t checkedClasses = 0;
    while (checkedFunctions < program.functions.size() || checkedClasses < program.classes.size()) {
      if (checkedFunctions < program.functions.size()) {
        FunctionStatement &function = *program.functions[checkedFunctions];
        attempt([&]() { checkFunction(function); });
        checkedFunctions++;
      } else {
        ClassStatement &declaration = *program.classes[checkedClasses];
        attempt([&]() { verifyClass(declaration); });
        checkedClasses++;
      }
    }
    if (failures > 0) {
      return;
    }
    attempt([&]() { finishProgram(); });
    if (failures == 0 && program.findsWarnings) {
      findUnused();
      findMissingFrees();
    }
  }

  void finishProgram() {
    finishClosures();
    finishThrows();
    finishBorrows();
    finishShapes();
    checkInitializationOrder();
    if (program.isLibraryBuild) {
      collectForeignExports();
    }
  }

  template <typename Action> bool attempt(Action action) {
    Scope *outerScope = scope;
    size_t outerFrames = frames.size();
    size_t outerJumps = jumps.size();
    size_t outerFunctions = program.functions.size();
    std::vector<std::string> outerLabels = pendingLabels;
    bool wasInsideDefer = insideDefer;
    bool wasProtected = isProtected;
    bool wasConstant = isConstant;
    bool wasEarly = isEarly;
    EarlyStatement *outerEarly = currentEarly;
    const ClassStatement *outerStatic = staticClass;
    int outerDepth = instanceDepth;
    try {
      action();
      return true;
    } catch (const CompileError &error) {
      while (frames.size() > outerFrames) {
        leaveFunction();
      }
      scope = outerScope;
      if (jumps.size() > outerJumps) {
        jumps.resize(outerJumps);
      }
      auto added = program.functions.begin() + static_cast<std::ptrdiff_t>(outerFunctions);
      program.functions.erase(std::remove_if(added, program.functions.end(),
                                             [](const FunctionStatement *function) {
                                               return function->kind == FunctionKind::Closure;
                                             }),
                              program.functions.end());
      pendingLabels = std::move(outerLabels);
      insideDefer = wasInsideDefer;
      isProtected = wasProtected;
      isConstant = wasConstant;
      isEarly = wasEarly;
      currentEarly = outerEarly;
      staticClass = outerStatic;
      instanceDepth = outerDepth;
      allowsPartialThis = false;
      allowsStruct = false;
      allowsStructValue = false;
      superCall = nullptr;
      comparing.clear();
      checkedArguments.clear();
      failures++;
      if (!error.isSilent) {
        addProblem(program.errors, error);
      }
      return false;
    }
  }

  static void addProblem(std::vector<CompileError> &problems, const CompileError &problem) {
    for (const CompileError &known : problems) {
      if (known.span.file == problem.span.file && known.span.offset == problem.span.offset) {
        return;
      }
    }
    problems.push_back(problem);
  }

  [[noreturn]] static void failSilently(Span span) {
    CompileError error(span, "this depends on something that is wrong");
    error.isSilent = true;
    throw error;
  }

  bool isOwnFile(size_t file) const {
    return !program.isLibrary(file) && !program.modules[file]->isForeign;
  }

  bool recovers(Span span) const {
    return isOwnFile(span.file) && (!bindings || bindings->empty());
  }

  void warn(Span span, const std::string &message) {
    if (!program.findsWarnings || !isOwnFile(span.file)) {
      return;
    }
    CompileError warning(span, message);
    warning.isWarning = true;
    addProblem(program.warnings, warning);
  }

  static bool isQuiet(const std::string &name) {
    return name[0] == '_' || name[0] == '%' || name == "default";
  }

  std::map<std::string, size_t> countNames(size_t file) const {
    std::map<std::string, size_t> counts;
    for (const Token &token : tokenize(sources[file].text, file)) {
      if (token.kind == TokenKind::Identifier) {
        counts[token.text]++;
      }
    }
    return counts;
  }

  void findUnused() {
    for (size_t file = 0; file < program.modules.size(); file++) {
      if (!isOwnFile(file)) {
        continue;
      }
      const Module &module = *program.modules[file];
      std::map<std::string, size_t> counts = countNames(file);
      std::set<std::string> exported;
      for (const Export &entry : module.exports) {
        if (!entry.request) {
          exported.insert(entry.local);
        }
      }
      auto check = [&](const std::string &name, Span span, const std::string &purpose) {
        if (!isQuiet(name) && !exported.contains(name) && counts[name] <= 1) {
          warn(span, purpose + " '" + name + "' is never used");
        }
      };
      for (const Import &entry : module.imports) {
        check(entry.local, entry.span, "the import");
      }
      for (const StatementPointer &statement : module.statements) {
        if (statement->kind == StatementKind::Function) {
          const auto &function = static_cast<const FunctionStatement &>(*statement);
          check(function.name, function.nameSpan, "the function");
        } else if (statement->kind == StatementKind::Class) {
          check(static_cast<const ClassStatement &>(*statement).name, statement->span, "the class");
        } else if (statement->kind == StatementKind::TypeDeclaration) {
          check(static_cast<const TypeStatement &>(*statement).name, statement->span, "the type");
        } else if (statement->kind == StatementKind::Enum) {
          check(static_cast<const EnumStatement &>(*statement).name, statement->span, "the enum");
        } else if (statement->kind == StatementKind::Variable) {
          const auto &variables = static_cast<const VariableStatement &>(*statement);
          for (const Declarator &declarator : variables.declarators) {
            if (!variables.isUsing) {
              check(declarator.name, declarator.span, "the variable");
            }
          }
        }
      }
    }
    for (const std::unique_ptr<Variable> &variable : program.variables) {
      if (variable->isLocal && !variable->isUsing && variable->uses == 0 &&
          !isQuiet(variable->name)) {
        warn(variable->span, "the variable '" + variable->name + "' is never used");
      }
    }
  }

  void noteRead(const Expression &expression) {
    if (expression.kind != ExpressionKind::Identifier) {
      return;
    }
    Variable *variable = static_cast<const IdentifierExpression &>(expression).variable;
    if (variable != nullptr && variable->owner == currentFunction) {
      variable->readUses++;
    }
  }

  void noteReceiver(const Expression &expression, FunctionStatement &method) {
    noteRead(expression);
    if (expression.kind != ExpressionKind::Identifier) {
      return;
    }
    Variable *variable = static_cast<const IdentifierExpression &>(expression).variable;
    if (variable != nullptr) {
      variable->receivers.push_back(&method);
    }
  }

  static bool isOnlyRead(const Variable &variable, std::set<const Variable *> &visited) {
    if (!visited.insert(&variable).second) {
      return true;
    }
    if (variable.uses != variable.readUses) {
      return false;
    }
    return std::all_of(variable.receivers.begin(), variable.receivers.end(), [&](const FunctionStatement *method) {
      return !method->isGenerator && !method->isAsync && method->overriders.empty() &&
             method->thisVariable != nullptr && isOnlyRead(*method->thisVariable, visited);
    });
  }

  bool importsServer() const {
    for (const std::unique_ptr<Module> &module : program.modules) {
      for (const ModuleRequest &request : module->requests) {
        if (!module->isLibrary && request.specifier == "mero:http") {
          return true;
        }
      }
    }
    return false;
  }

  void findMissingFrees() {
    if (usesAllocator || importsServer()) {
      return;
    }
    for (const std::unique_ptr<Variable> &variable : program.variables) {
      std::set<const Variable *> visited;
      if (variable->isOwner && !variable->isGlobal && !variable->isUsing && !variable->isMutated &&
          isOnlyRead(*variable, visited)) {
        warn(variable->span, "'" + variable->name + "' is never freed, declare it with 'using' or free it");
      }
    }
  }

  static bool ownsMemory(const Expression &expression) {
    const Expression &value = withoutCasts(expression);
    if (value.type.kind != TypeKind::Array && value.type.kind != TypeKind::Object) {
      return false;
    }
    return value.kind == ExpressionKind::Array || value.kind == ExpressionKind::Object ||
           value.kind == ExpressionKind::New || isFresh(value);
  }

  static std::string parametersOf(const FunctionStatement &function) {
    std::string text = "(";
    for (const Parameter &parameter : function.parameters) {
      if (parameter.name[0] == '%' && parameter.name != "%") {
        continue;
      }
      if (text.size() > 1) {
        text += ", ";
      }
      if (parameter.isRest) {
        text += "...";
      }
      text += parameter.name;
      if (parameter.defaultValue) {
        text += "?";
      }
      text += ": " + typeName(parameter.type);
    }
    return text + ")";
  }

  static std::string showFunction(const FunctionStatement &function) {
    std::string text = function.name + parametersOf(function);
    if (function.returnType) {
      text += ": " + typeName(*function.returnType);
    }
    return text;
  }

  static std::string showVariable(const Variable &variable) {
    std::string keyword = "let ";
    if (variable.isConst) {
      keyword = "const ";
    }
    return keyword + variable.name + ": " + typeName(variable.type);
  }

  void note(Span span, Span target, const std::string &name, const std::string &detail) const {
    if (program.findsReferences && isOwnFile(span.file)) {
      program.references.push_back({span, target, name, detail});
    }
  }

  void noteVariable(Span span, const Variable &variable) const {
    if (program.findsReferences && variable.isDeclared) {
      note(span, variable.span, variable.name, showVariable(variable));
    }
  }

  void noteFunction(Span span, const FunctionStatement &function) const {
    if (program.findsReferences) {
      std::string keyword = "function ";
      if (function.owner != nullptr) {
        keyword = function.owner->name + ".";
      }
      note(span, function.nameSpan, function.name, keyword + showFunction(function));
    }
  }

  void noteMember(Span span, const Member &member) const {
    if (!program.findsReferences) {
      return;
    }
    if (member.method != nullptr) {
      noteFunction(span, *member.method);
      if (member.setter != nullptr) {
        noteFunction(span, *member.setter);
      }
      return;
    }
    if (member.setter != nullptr) {
      noteFunction(span, *member.setter);
      return;
    }
    if (member.span.offset != 0) {
      note(span, member.span, member.name, member.name + ": " + typeName(member.type));
    }
  }

  void noteEntity(Span span, const Entity &entity) const {
    if (!program.findsReferences) {
      return;
    }
    if (entity.declaration != nullptr) {
      note(span, entity.declaration->span, entity.declaration->name, "class " + entity.declaration->name);
    } else if (entity.enumeration != nullptr) {
      note(span, entity.enumeration->span, entity.enumeration->name, "enum " + entity.enumeration->name);
    } else if (entity.type != nullptr) {
      std::string detail = "type " + entity.type->name;
      if (entity.type->resolved) {
        detail += " = " + typeName(*entity.type->resolved);
      }
      note(span, entity.type->span, entity.type->name, detail);
    } else if (entity.symbol != nullptr) {
      noteSymbol(span, *entity.symbol);
    }
  }

  void noteSymbol(Span span, const Symbol &symbol) const {
    const Symbol *found = &symbol;
    while (found->alias != nullptr) {
      found = found->alias;
    }
    if (found->function != nullptr) {
      noteFunction(span, *found->function);
    } else if (found->variable != nullptr) {
      noteVariable(span, *found->variable);
    } else if (found->declaration != nullptr) {
      note(span, found->declaration->span, found->declaration->name, "class " + found->declaration->name);
    } else if (found->enumeration != nullptr) {
      note(span, found->enumeration->span, found->enumeration->name, "enum " + found->enumeration->name);
    }
  }

  void noteDeclarations() const {
    if (!program.findsReferences) {
      return;
    }
    for (size_t file = 0; file < program.modules.size(); file++) {
      if (!isOwnFile(file)) {
        continue;
      }
      for (const StatementPointer &statement : program.modules[file]->statements) {
        Entity entity;
        if (statement->kind == StatementKind::Class) {
          entity.declaration = static_cast<ClassStatement *>(statement.get());
          for (const ClassField &field : entity.declaration->fields) {
            note(field.span, field.span, field.name, field.name + ": " + typeName(field.type));
          }
          for (const auto *methods : {&entity.declaration->methods, &entity.declaration->getters,
                                      &entity.declaration->setters}) {
            for (const std::unique_ptr<FunctionStatement> &method : *methods) {
              noteFunction(method->nameSpan, *method);
            }
          }
        } else if (statement->kind == StatementKind::Enum) {
          entity.enumeration = static_cast<EnumStatement *>(statement.get());
          for (const EnumMember &member : entity.enumeration->members) {
            note(member.span, member.span, member.name, entity.enumeration->name + "." + member.name);
          }
        } else if (statement->kind == StatementKind::TypeDeclaration) {
          entity.type = static_cast<TypeStatement *>(statement.get());
          for (const TypeMember &member : entity.type->type.members) {
            note(member.span, member.span, member.name, member.name);
          }
        } else if (statement->kind == StatementKind::Function) {
          const auto &function = static_cast<const FunctionStatement &>(*statement);
          noteFunction(function.nameSpan, function);
        }
        noteEntity(statement->span, entity);
      }
      noteModuleNames(*units[file]);
    }
  }

  void noteModuleNames(const Unit &unit) const {
    if (!program.findsReferences) {
      return;
    }
    for (const Import &entry : unit.module->imports) {
      Visits visits;
      noteEntity(entry.span, findImport(unit, entry, visits));
    }
    for (const Export &entry : unit.module->exports) {
      Visits visits;
      bool isWritten = sources[entry.span.file].text.compare(entry.span.offset, entry.local.size(), entry.local) == 0;
      if (entry.name != "*" && entry.local != "*" && isWritten) {
        noteEntity(entry.span, findExport(unit, entry.name, visits));
      }
    }
  }

  void suggest(const std::string &name, const std::string &detail, CompletionKind kind) const {
    if (name.empty() || name[0] == '%' || name[0] == '[' || name == completionName) {
      return;
    }
    for (const Completion &known : program.completions) {
      if (known.name == name) {
        return;
      }
    }
    program.completions.push_back({name, detail, kind});
  }

  void suggestSymbol(const std::string &name, const Symbol &symbol) const {
    const Symbol *found = &symbol;
    while (found->alias != nullptr) {
      found = found->alias;
    }
    if (found->variable != nullptr) {
      suggest(name, typeName(found->variable->type), CompletionKind::Variable);
    } else if (found->function != nullptr) {
      suggest(name, showFunction(*found->function), CompletionKind::Function);
    } else if (found->declaration != nullptr || found->enumeration != nullptr) {
      suggest(name, name, CompletionKind::Type);
    } else if (found->space != nullptr) {
      suggest(name, name, CompletionKind::Module);
    }
  }

  void suggestNames() const {
    for (const Scope *candidate = scope; candidate != nullptr; candidate = candidate->parent) {
      for (const auto &[name, symbol] : candidate->symbols) {
        suggestSymbol(name, symbol);
      }
    }
    for (const auto &[name, symbol] : units[program.prelude]->root.symbols) {
      suggestSymbol(name, symbol);
    }
    for (const char *name : {"console", "Math", "JSON", "Date", "Promise", "Object", "Array", "Number", "String",
                             "URL", "URLSearchParams", "Headers", "AbortController", "TextEncoder", "TextDecoder",
                             "performance"}) {
      suggest(name, name, CompletionKind::Module);
    }
    for (const char *name : {"free", "createArena", "setAllocator", "setTimeout", "setInterval", "clearTimeout",
                             "clearInterval", "detach", "fetch", "structuredClone", "queueMicrotask", "parseInt",
                             "parseFloat", "isNaN", "isFinite", "encodeURIComponent", "decodeURIComponent", "encodeURI",
                             "decodeURI", "btoa", "atob"}) {
      suggest(name, std::string(name) + "()", CompletionKind::Function);
    }
  }

  void suggestTypes(Span span) const {
    const Unit &unit = *units[span.file];
    for (const Unit *candidate : {&unit, static_cast<const Unit *>(units[program.prelude].get())}) {
      for (const auto &[name, type] : candidate->types) {
        suggest(name, name, CompletionKind::Type);
      }
      for (const auto &[name, type] : candidate->classes) {
        suggest(name, name, CompletionKind::Type);
      }
      for (const auto &[name, type] : candidate->enums) {
        suggest(name, name, CompletionKind::Type);
      }
    }
    for (const char *name : {"number", "string", "boolean", "void", "null", "undefined", "never", "int8", "int16",
                             "int32", "int64", "uint8", "uint16", "uint32", "uint64", "float32", "Array", "Slice",
                             "FixedArray", "Allocator", "Pointer"}) {
      if (std::string(name) == "Pointer" || std::string(name) == "Array" || std::string(name) == "Slice" ||
          std::string(name) == "FixedArray" || std::string(name) == "null" || std::string(name) == "undefined" ||
          std::string(name) == "never" || typeFromName(name)) {
        suggest(name, name, CompletionKind::Type);
      }
    }
  }

  void suggestMember(const Member &member) const {
    if (member.access != Access::Public && (currentClass() == nullptr || !derivesFrom(currentClass(), member.owner))) {
      return;
    }
    if (member.kind == MemberKind::Method && member.method != nullptr) {
      suggest(member.name, showFunction(*member.method), CompletionKind::Method);
    } else if (member.kind == MemberKind::Method) {
      suggest(member.name, typeName(member.type), CompletionKind::Method);
    } else if (member.method != nullptr && member.method->returnType) {
      suggest(member.name, typeName(*member.method->returnType), CompletionKind::Field);
    } else {
      suggest(member.name, typeName(member.type), CompletionKind::Field);
    }
  }

  void suggestMembers(Type type) const {
    if (type.kind == TypeKind::Object) {
      for (const Member &member : type.shape->members) {
        suggestMember(member);
      }
      return;
    }
    if (type.kind == TypeKind::Union) {
      for (Type member : alternativesOf(withoutNullish(type))) {
        suggestMembers(widenLiteral(member));
      }
      return;
    }
    std::vector<std::string> names;
    if (widenLiteral(type) == Type::String) {
      suggest("length", "number", CompletionKind::Field);
      names = {"slice", "substring", "at", "charAt", "charCodeAt", "codePointAt", "indexOf", "lastIndexOf", "includes",
               "startsWith", "endsWith", "trim", "trimStart", "trimEnd", "toUpperCase", "toLowerCase", "padStart",
               "padEnd", "repeat", "concat", "normalize", "localeCompare", "split", "replace", "replaceAll", "match",
               "matchAll", "search"};
    } else if (isSequence(type) || type.kind == TypeKind::Tuple) {
      suggest("length", "number", CompletionKind::Field);
      names = {"view", "join", "map", "filter", "forEach", "reduce", "some", "every", "findIndex", "sort"};
      if (type.kind == TypeKind::Array) {
        names.insert(names.end(), {"slice", "concat", "flat", "flatMap", "find", "findLast", "findLastIndex", "at",
                                   "includes", "indexOf", "lastIndexOf", "reduceRight", "toSorted", "toReversed",
                                   "toSpliced", "with", "keys", "values", "entries"});
      }
      if (type.kind == TypeKind::Array && !type.isReadonly) {
        names.insert(names.end(), {"push", "pop", "shift", "unshift", "splice", "reverse", "fill", "copyWithin"});
      }
    } else if (isNumeric(type)) {
      names = {"toString", "toFixed", "toPrecision", "toExponential"};
    } else if (type == Type::Boolean) {
      names = {"toString"};
    }
    for (const std::string &name : names) {
      suggest(name, name + "()", CompletionKind::Method);
    }
  }

  void completeMember(const MemberExpression &member, Type type) const {
    if (member.property == completionName) {
      suggestMembers(type);
      failSilently(member.span);
    }
  }

  void completeStatic(const MemberExpression &member) const {
    if (member.property != completionName) {
      return;
    }
    const Symbol *symbol = symbolOf(*member.object);
    if (symbol->enumeration != nullptr) {
      for (const EnumMember &entry : symbol->enumeration->members) {
        suggest(entry.name, symbol->enumeration->name + "." + entry.name, CompletionKind::Field);
      }
    }
    for (const ClassStatement *owner = symbol->declaration; owner != nullptr; owner = owner->base) {
      for (const ClassField &field : owner->fields) {
        if (field.isStatic) {
          suggest(field.name, typeName(field.type), CompletionKind::Field);
        }
      }
      for (const std::unique_ptr<FunctionStatement> &method : owner->methods) {
        if (method->isStatic) {
          suggest(method->name, showFunction(*method), CompletionKind::Method);
        }
      }
    }
    failSilently(member.span);
  }

  void completeNamespace(const MemberExpression &member, const Unit &space) const {
    if (member.property != completionName) {
      return;
    }
    for (const Export &entry : space.module->exports) {
      Visits visits;
      Entity found = findExport(space, entry.name, visits);
      if (entry.name == "*" || entry.name == "default") {
        continue;
      }
      if (found.symbol != nullptr) {
        suggestSymbol(entry.name, *found.symbol);
      } else {
        suggest(entry.name, entry.name, CompletionKind::Type);
      }
    }
    failSilently(member.span);
  }

  std::vector<std::unique_ptr<Unit>> units;
  std::unordered_map<const Enumeration *, const EnumStatement *> enumerations;
  Scope *scope = nullptr;
  FunctionStatement *currentFunction = nullptr;
  std::vector<ReturnStatement *> *currentReturns = nullptr;
  std::vector<JumpTarget> jumps;
  std::vector<std::string> pendingLabels;
  bool insideDefer = false;
  bool isProtected = false;
  std::vector<DeferredCall> deferredCalls;
  std::vector<ForwardedText> forwardedTexts;
  Flow flow;
  Flow returnFlow = unreachable;
  const Expression *superCall = nullptr;
  bool allowsPartialThis = false;
  bool allowsStruct = false;
  bool allowsStructValue = false;
  const ClassStatement *staticClass = nullptr;
  std::vector<Frame> frames;
  size_t nextSequence = 1;
  Bindings bindings;
  std::set<const Expression *> checkedArguments;
  int instanceDepth = 0;
  const FunctionStatement *chosenOverload = nullptr;
  bool isConstant = false;
  std::unordered_map<const Shape *, TypeStatement *> shapeOwners;
  std::unordered_map<const FunctionStatement *, Scope *> homes;
  std::vector<FunctionExpression *> functionExpressions;
  std::vector<IdentifierExpression *> functionReferences;
  std::vector<ClosureSite> closureSites;
  std::vector<KeptSite> keptSites;
  std::vector<std::pair<Shape *, Shape *>> conversions;
  std::set<std::pair<const Shape *, const Shape *>> comparing;
  size_t declaredGlobals = 0;
  std::vector<TopLevelCall> topLevelCalls;
  bool isEarly = true;

  struct EarlyStatement {
    std::vector<TopLevelCall> calls;
    std::vector<std::pair<const Variable *, Span>> uses;
  };

  std::map<const Statement *, EarlyStatement> earlyStatements;
  EarlyStatement *currentEarly = nullptr;

  const Unit &targetOf(const Unit &unit, size_t request) const {
    return *units[unit.module->requests[request].file];
  }

  Entity findImport(const Unit &unit, const Import &entry, Visits &visits) const {
    const Unit &target = targetOf(unit, entry.request);
    Entity result;
    if (entry.name == "*") {
      result.symbol = &target.self;
    } else {
      result = findExport(target, entry.name, visits);
    }
    result.isTypeOnly = result.isTypeOnly || entry.isTypeOnly;
    return result;
  }

  static Entity findDeclared(const Unit &unit, const std::string &name) {
    Entity result;
    if (auto entry = unit.root.symbols.find(name); entry != unit.root.symbols.end()) {
      result.symbol = &entry->second;
      result.isTypeOnly = entry->second.isTypeOnly;
    }
    if (auto entry = unit.types.find(name); entry != unit.types.end()) {
      result.type = entry->second;
    }
    if (auto entry = unit.classes.find(name); entry != unit.classes.end()) {
      result.declaration = entry->second;
    }
    if (auto entry = unit.enums.find(name); entry != unit.enums.end()) {
      result.enumeration = entry->second;
    }
    return result;
  }

  Entity findLocal(const Unit &unit, const std::string &name, Visits &visits) const {
    for (const Import &entry : unit.module->imports) {
      if (entry.local == name) {
        return findImport(unit, entry, visits);
      }
    }
    return findDeclared(unit, name);
  }

  Entity findExport(const Unit &unit, const std::string &name, Visits &visits) const {
    if (!visits.insert({&unit, name}).second) {
      return {};
    }
    for (const Export &entry : unit.module->exports) {
      if (entry.name != name || name == "*") {
        continue;
      }
      Entity result;
      if (!entry.request) {
        result = findLocal(unit, entry.local, visits);
      } else if (entry.local == "*") {
        result.symbol = &targetOf(unit, *entry.request).self;
      } else {
        result = findExport(targetOf(unit, *entry.request), entry.local, visits);
      }
      result.isTypeOnly = result.isTypeOnly || entry.isTypeOnly;
      return result;
    }
    Entity result;
    for (const Export &entry : unit.module->exports) {
      if (entry.name != "*" || name == "default") {
        continue;
      }
      Entity found = findExport(targetOf(unit, *entry.request), name, visits);
      found.isTypeOnly = found.isTypeOnly || entry.isTypeOnly;
      if (result.exists() && found.exists() && !result.isSame(found)) {
        throw CompileError(entry.span, "'" + name + "' is exported by more than one of these files");
      }
      if (found.exists() && (!result.exists() || result.isTypeOnly)) {
        result = found;
      }
    }
    return result;
  }

  void declareNames(Unit &unit) {
    scope = &unit.root;
    declareTypes(unit);
    for (const StatementPointer &statement : unit.module->statements) {
      attempt([&]() {
        if (statement->kind == StatementKind::Function) {
          auto *function = static_cast<FunctionStatement *>(statement.get());
          declare(function->span, function->name).function = function;
        }
      });
    }
    attempt([&]() { hoistVariables(unit.module->statements); });
    attempt([&]() { reserveVariables(unit.module->statements); });
  }

  void bindImports(Unit &unit) {
    scope = &unit.root;
    for (const Import &entry : unit.module->imports) {
      attempt([&]() { bindImport(unit, entry); });
    }
  }

  bool isGlobalOf(const Unit &target, const std::string &name) const {
    for (size_t file = 0; file < units.size(); file++) {
      if (units[file].get() == &target) {
        return isLibraryGlobal(sources[file].path, name);
      }
    }
    return false;
  }

  void refuseBuiltIn(const Unit &target, const std::string &name, Span span) const {
    if (!program.isLibrary(span.file) && isGlobalOf(target, name)) {
      throw CompileError(span, "'" + name + "' is built in, so it needs no import");
    }
  }

  void bindImport(Unit &unit, const Import &entry) {
    Visits visits;
    refuseBuiltIn(targetOf(unit, entry.request), entry.name, entry.span);
    Entity found = findImport(unit, entry, visits);
    if (entry.name == completionName) {
      MemberExpression member(entry.span, nullptr, completionName);
      completeNamespace(member, targetOf(unit, entry.request));
    }
    if (!found.exists()) {
      throw CompileError(entry.span, "'" + unit.module->requests[entry.request].specifier + "' does not export '" +
                                         entry.name + "'");
    }
    if (found.namesType()) {
      declareTypeName(unit, entry.span, entry.local);
    }
    if (found.type != nullptr) {
      unit.types[entry.local] = found.type;
    }
    if (found.declaration != nullptr) {
      unit.classes[entry.local] = found.declaration;
    }
    if (found.enumeration != nullptr) {
      unit.enums[entry.local] = found.enumeration;
    }
    if (found.symbol != nullptr) {
      Symbol &symbol = declare(entry.span, entry.local);
      symbol.alias = found.symbol;
      symbol.isTypeOnly = found.isTypeOnly;
    }
  }

  void checkExports(const Unit &unit) {
    std::set<std::string> names;
    for (const Export &entry : unit.module->exports) {
      attempt([&]() { checkExport(unit, entry, names); });
    }
  }

  void checkExport(const Unit &unit, const Export &entry, std::set<std::string> &names) const {
    if (entry.name == "*") {
      return;
    }
    if (!names.insert(entry.name).second) {
      throw CompileError(entry.span, "'" + entry.name + "' is exported twice");
    }
    if (entry.request) {
      refuseBuiltIn(targetOf(unit, *entry.request), entry.local, entry.span);
    }
    Visits visits;
    if (findExport(unit, entry.name, visits).exists()) {
      return;
    }
    if (entry.request) {
      throw CompileError(entry.span, "'" + unit.module->requests[*entry.request].specifier + "' does not export '" +
                                         entry.local + "'");
    }
    throw CompileError(entry.span, "cannot find '" + entry.local + "'");
  }

  void collectForeignExports() {
    const Unit &unit = *units[0];
    for (const Export &entry : unit.module->exports) {
      if (entry.name == "*") {
        throw CompileError(entry.span, "a library has to export its functions by name");
      }
      Visits visits;
      const Symbol *symbol = findExport(unit, entry.name, visits).symbol;
      if (symbol == nullptr || symbol->function == nullptr) {
        if (symbol != nullptr && symbol->enumeration == nullptr) {
          throw CompileError(entry.span, "a library can only export functions and types, not '" + entry.name + "'");
        }
        continue;
      }
      const FunctionStatement &function = *symbol->function;
      if (function.isForeign || function.generic || !function.overloads.empty()) {
        throw CompileError(entry.span, "'" + entry.name + "' cannot be exported from a library, write a function for it");
      }
      if (entry.name.starts_with("mero_") || entry.name == "main" || entry.name == "default") {
        throw CompileError(entry.span, "'" + entry.name + "' cannot be the name of a C function");
      }
      for (const Parameter &parameter : function.parameters) {
        if (!isForeignValue(parameter.type)) {
          failForeign(parameter.type, parameter.span, "passed from C");
        }
      }
      if (*function.returnType != Type::Void && !isForeignValue(*function.returnType)) {
        failForeign(*function.returnType, function.span, "returned to C");
      }
      program.foreignExports.push_back({entry.name, &function});
    }
    if (program.foreignExports.empty()) {
      throw CompileError({}, "a library needs at least one exported function");
    }
  }

  void prepareErrors() {
    ClassStatement *declaration = units[program.prelude]->classes.at("Error");
    program.errorClass = declaration;
    for (const char *name : {"%line", "%column"}) {
      ClassField field;
      field.span = declaration->span;
      field.name = name;
      field.typeNode = TypeNode();
      field.typeNode->span = declaration->span;
      field.typeNode->name = "number32";
      field.initializer = std::make_unique<NumberExpression>(declaration->span, constantFromDouble(0));
      field.access = Access::Private;
      declaration->fields.push_back(std::move(field));
    }
  }

  Type errorType() const {
    return objectOf(program.errorClass->shape);
  }

  bool isError(Type type) const {
    return type.kind == TypeKind::Object && type.shape->declaration != nullptr &&
           derivesFrom(type.shape->declaration, program.errorClass);
  }

  Entity typeNamed(const std::string &name, Span span) const {
    if (name == completionName) {
      suggestTypes(span);
      failSilently(span);
    }
    Entity found = findNamedType(name, span);
    if (found.namesType() && name.find('.') == std::string::npos) {
      noteEntity(span, found);
    }
    return found;
  }

  Entity findNamedType(const std::string &name, Span span) const {
    const Unit *unit = units[span.file].get();
    size_t start = 0;
    for (size_t dot = name.find('.'); dot != std::string::npos; dot = name.find('.', start)) {
      const Symbol *symbol = nullptr;
      if (start == 0) {
        symbol = findDeclared(*unit, name.substr(0, dot)).symbol;
      } else {
        Visits visits;
        symbol = findExport(*unit, name.substr(start, dot - start), visits).symbol;
      }
      if (symbol != nullptr && symbol->alias != nullptr) {
        symbol = symbol->alias;
      }
      if (symbol == nullptr || symbol->space == nullptr) {
        return {};
      }
      unit = symbol->space;
      start = dot + 1;
    }
    if (start == 0) {
      Entity found = findDeclared(*unit, name);
      if (found.exists()) {
        return found;
      }
      found = findDeclared(*units[program.prelude], name);
      auto global = program.globals.find(name);
      if (!found.exists() && global != program.globals.end()) {
        return findDeclared(*units[global->second], name);
      }
      return found;
    }
    if (isGlobalOf(*unit, name.substr(start))) {
      return {};
    }
    Visits visits;
    return findExport(*unit, name.substr(start), visits);
  }

  static void requireValue(const Entity &entity, const std::string &name, Span span) {
    if (entity.isTypeOnly) {
      throw CompileError(span, "'" + name + "' is only imported or exported as a type, so it cannot be used as a value");
    }
  }

  void requireValue(const std::string &name, Span span) const {
    const Symbol *symbol = lookupEntry(name);
    if (symbol != nullptr && symbol->isTypeOnly) {
      Entity entity;
      entity.isTypeOnly = true;
      requireValue(entity, name, span);
    }
  }

  void openNamespace(ExpressionPointer &expression) const {
    if (expression->kind != ExpressionKind::Member) {
      return;
    }
    auto &member = static_cast<MemberExpression &>(*expression);
    openNamespace(member.object);
    if (member.object->kind != ExpressionKind::Identifier) {
      return;
    }
    const std::string name = static_cast<const IdentifierExpression &>(*member.object).name;
    const Symbol *symbol = lookup(name);
    if (symbol == nullptr || symbol->space == nullptr) {
      return;
    }
    requireValue(name, member.object->span);
    completeNamespace(member, *symbol->space);
    refuseBuiltIn(*symbol->space, member.property, member.span);
    Visits visits;
    Entity found = findExport(*symbol->space, member.property, visits);
    if (found.symbol == nullptr) {
      throw CompileError(member.span, "'" + name + "' does not export '" + member.property + "'");
    }
    std::string whole = name + "." + member.property;
    requireValue(found, whole, member.span);
    expression = std::make_unique<IdentifierExpression>(member.span, whole);
  }

  static void declareTypeName(const Unit &unit, Span span, const std::string &name) {
    if (typeFromName(name) || name == "Array" || name == "Slice" || name == "FixedArray" || name == "Pointer") {
      throw CompileError(span, "'" + name + "' is a built-in type");
    }
    if (findDeclared(unit, name).namesType()) {
      throw CompileError(span, "'" + name + "' is already declared in this scope");
    }
  }

  void declareTypes(Unit &unit) {
    for (const StatementPointer &statement : unit.module->statements) {
      attempt([&]() { declareType(unit, statement); });
    }
  }

  void declareType(Unit &unit, const StatementPointer &statement) {
    if (statement->kind == StatementKind::TypeDeclaration) {
      auto &type = static_cast<TypeStatement &>(*statement);
      declareTypeName(unit, type.span, type.name);
      unit.types[type.name] = &type;
      if (type.type.kind == TypeNodeKind::Object && !type.generic) {
        type.shape = createShape(type.name);
        type.shape->isForeign = type.isForeign;
        shapeOwners[type.shape] = &type;
      }
    } else if (statement->kind == StatementKind::Class) {
      auto &declaration = static_cast<ClassStatement &>(*statement);
      declareTypeName(unit, declaration.span, declaration.name);
      unit.classes[declaration.name] = &declaration;
      declare(declaration.span, declaration.name).declaration = &declaration;
      if (!declaration.generic) {
        declaration.shape = createShape(declaration.name);
        declaration.shape->declaration = &declaration;
        program.classes.push_back(&declaration);
      }
    } else if (statement->kind == StatementKind::Enum) {
      auto &enumeration = static_cast<EnumStatement &>(*statement);
      declareTypeName(unit, enumeration.span, enumeration.name);
      unit.enums[enumeration.name] = &enumeration;
      enumerations[&enumeration.enumeration] = &enumeration;
      declare(enumeration.span, enumeration.name).enumeration = &enumeration;
      completeEnum(enumeration);
    }
  }

  bool prepareGlobal(const std::string &name, size_t file) {
    for (const StatementPointer &statement : units[file]->module->statements) {
      if (statement->kind != StatementKind::Variable) {
        continue;
      }
      auto &variables = static_cast<VariableStatement &>(*statement);
      bool isMatch = std::any_of(variables.declarators.begin(), variables.declarators.end(),
                                 [&](const Declarator &declarator) { return declarator.name == name; });
      if (!isMatch || variables.isHoisted || earlyStatements.contains(statement.get())) {
        continue;
      }
      EarlyStatement *outerEarly = std::exchange(currentEarly, &earlyStatements[statement.get()]);
      bool wasEarly = std::exchange(isEarly, true);
      std::vector<TopLevelCall> outerCalls = std::exchange(topLevelCalls, {});
      size_t outerGlobals = declaredGlobals;
      FunctionStatement nothing(statement->span);
      std::vector<ReturnStatement *> returns;
      enterFunction(nothing, units[file]->root, returns);
      currentFunction = nullptr;
      {
        BindingScope environment(*this, nullptr);
        checkVariables(variables);
      }
      leaveFunction();
      for (Declarator &declarator : variables.declarators) {
        declarator.variable->globalIndex = std::numeric_limits<size_t>::max();
      }
      declaredGlobals = outerGlobals;
      currentEarly->calls = std::exchange(topLevelCalls, std::move(outerCalls));
      isEarly = wasEarly;
      currentEarly = outerEarly;
      return true;
    }
    return false;
  }

  bool finishEarly(Statement &statement) {
    auto entry = earlyStatements.find(&statement);
    if (entry == earlyStatements.end()) {
      return false;
    }
    for (const auto &[variable, span] : entry->second.uses) {
      if (variable->globalIndex == std::numeric_limits<size_t>::max()) {
        throw CompileError(span, "'" + variable->name + "' is used before it is declared");
      }
    }
    for (TopLevelCall call : entry->second.calls) {
      call.declaredGlobals = declaredGlobals;
      topLevelCalls.push_back(call);
    }
    for (Declarator &declarator : static_cast<VariableStatement &>(statement).declarators) {
      declarator.variable->globalIndex = declaredGlobals;
      declaredGlobals++;
    }
    return true;
  }

  static bool mentionsValue(const TypeNode &node) {
    return node.kind == TypeNodeKind::TypeOf ||
           std::any_of(node.arguments.begin(), node.arguments.end(), mentionsValue) ||
           std::any_of(node.members.begin(), node.members.end(),
                       [](const TypeMember &member) { return mentionsValue(member.type); });
  }

  void completeTypes(bool withValues) {
    for (size_t file : program.order) {
      for (const StatementPointer &statement : units[file]->module->statements) {
        if (statement->kind != StatementKind::TypeDeclaration) {
          continue;
        }
        auto &type = static_cast<TypeStatement &>(*statement);
        if (!type.generic && mentionsValue(type.type) == withValues) {
          attempt([&]() { completeType(type); });
        }
      }
    }
  }

  void completeTypes() {
    completeTypes(false);
    if (failures > 0) {
      return;
    }
    for (size_t index = 0; index < program.classes.size(); index++) {
      ClassStatement &declaration = *program.classes[index];
      attempt([&]() { completeClass(declaration); });
    }
    if (failures > 0) {
      return;
    }
    for (size_t file : program.order) {
      for (const StatementPointer &statement : units[file]->module->statements) {
        if (statement->kind != StatementKind::Function) {
          continue;
        }
        auto &function = static_cast<FunctionStatement &>(*statement);
        if (!function.generic) {
          attempt([&]() { prepareFunction(function); });
          program.functions.push_back(&function);
        }
      }
    }
    if (failures > 0) {
      return;
    }
    completeTypes(true);
    isEarly = false;
  }

  void prepareFunction(FunctionStatement &function) {
    if (function.isPrepared || function.generic || function.kind != FunctionKind::Declaration ||
        function.owner != nullptr || function.parent != nullptr) {
      return;
    }
    BindingScope environment(*this, nullptr);
    Scope *outer = std::exchange(scope, &units[function.span.file]->root);
    prepareSignature(function);
    scope = outer;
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
      result.isOptional = member.isOptional;
      result.span = member.span;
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

  template <typename Declaration> struct ActiveGuard {
    explicit ActiveGuard(Declaration &declaration) : declaration(declaration) {}
    ~ActiveGuard() {
      declaration.isBroken = declaration.state == CheckState::Active;
    }

    Declaration &declaration;
  };

  struct ScopeGuard {
    ScopeGuard(Checker &checker, Scope *scope) : checker(checker), outer(std::exchange(checker.scope, scope)) {}
    ~ScopeGuard() {
      checker.scope = outer;
    }

    Checker &checker;
    Scope *outer;
  };

  void completeType(TypeStatement &statement) {
    if (statement.state == CheckState::Done) {
      return;
    }
    if (statement.isBroken) {
      failSilently(statement.span);
    }
    if (statement.state == CheckState::Active) {
      throw CompileError(statement.span, "'" + statement.name + "' refers to itself");
    }
    statement.state = CheckState::Active;
    ActiveGuard<TypeStatement> active(statement);
    BindingScope environment(*this, statement.bindings);
    ScopeGuard home(*this, &units[statement.span.file]->root);
    if (statement.shape == nullptr) {
      statement.resolved = resolveType(statement.type);
      if (statement.resolved->kind == TypeKind::Object && statement.resolved->shape->name.empty()) {
        statement.resolved->shape->name = statement.name;
      }
      statement.state = CheckState::Done;
      return;
    }
    for (const TypeNode &base : statement.bases) {
      TypeStatement *found = typeNamed(base.name, base.span).type;
      if (found == nullptr) {
        throw CompileError(base.span, "cannot find interface '" + base.name + "'");
      }
      if (!found->generic) {
        completeType(*found);
      }
      Type type = resolveType(base);
      if (type.kind != TypeKind::Object || type.shape->declaration != nullptr) {
        throw CompileError(base.span, "an interface can only extend another interface");
      }
      for (const Member &member : declaredMembers(*type.shape)) {
        const Member *existing = findMember(*statement.shape, member.name);
        if (existing == nullptr) {
          statement.shape->members.push_back(member);
        } else if (existing->type != member.type || existing->kind != member.kind) {
          throw CompileError(base.span, "'" + member.name + "' already has type '" + typeName(existing->type) + "'");
        }
      }
    }
    bool outerStruct = std::exchange(allowsStruct, statement.isForeign);
    addTypeMembers(*statement.shape, statement.type);
    allowsStruct = outerStruct;
    if (statement.isForeign) {
      for (const Member &member : statement.shape->members) {
        if (member.kind == MemberKind::Method || member.isOptional || !isForeignField(member.type)) {
          throw CompileError(statement.span, "'" + member.name + "' has a type that a C struct cannot hold");
        }
        if (isStruct(member.type)) {
          requireComplete(member.type, statement.span);
        }
      }
    }
    completeShape(*statement.shape);
    statement.resolved = objectOf(statement.shape);
    statement.state = CheckState::Done;
  }

  void addClassMember(ClassStatement &declaration, Member member, Span span) {
    member.owner = &declaration;
    member.span = span;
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
      if (member.method != nullptr && (member.method->generic || existing.method->generic)) {
        throw CompileError(span, "a method with type parameters cannot be overridden");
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
    if (method == nullptr || method->generic) {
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
    if (method.generic) {
      return;
    }
    prepareSignature(method);
    program.functions.push_back(&method);
  }

  void completeClass(ClassStatement &declaration) {
    if (declaration.state == CheckState::Done) {
      return;
    }
    if (declaration.isBroken) {
      failSilently(declaration.span);
    }
    if (declaration.state == CheckState::Active) {
      throw CompileError(declaration.span, "'" + declaration.name + "' cannot extend itself");
    }
    declaration.state = CheckState::Active;
    ActiveGuard<ClassStatement> active(declaration);
    BindingScope environment(*this, declaration.bindings);
    if (!declaration.baseName.empty()) {
      Entity found = typeNamed(declaration.baseName, declaration.baseSpan);
      ClassStatement *base = found.declaration;
      if (base == nullptr) {
        throw CompileError(declaration.baseSpan, "cannot find class '" + declaration.baseName + "'");
      }
      requireValue(found, declaration.baseName, declaration.baseSpan);
      if (base->generic) {
        base = &instantiateClass(*base, resolveArguments(*base->generic, base->name, declaration.baseArguments, declaration.baseSpan));
      } else if (!declaration.baseArguments.empty()) {
        throw CompileError(declaration.baseSpan, "'" + declaration.baseName + "' does not take type arguments");
      }
      completeClass(*base);
      declaration.base = base;
      declaration.base->derived.push_back(&declaration);
      declaration.shape->members = declaration.base->shape->members;
      declaration.virtuals = declaration.base->virtuals;
    }
    std::set<std::string> statics;
    for (ClassField &field : declaration.fields) {
      field.owner = &declaration;
      if (field.isStatic && declaration.bindings) {
        throw CompileError(field.span, "static fields in a class with type parameters are not supported yet");
      }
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
        field.variable->span = field.span;
        field.variable->isDeclared = true;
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
    BindingScope environment(*this, declaration.bindings);
    for (const Member &member : declaration.shape->members) {
      if (member.owner != &declaration) {
        continue;
      }
      for (const FunctionStatement *method : {member.method, member.setter}) {
        if (method == nullptr || method->generic) {
          continue;
        }
        if (!method->returnType || (method->overridden != nullptr && !method->overridden->returnType)) {
          failSilently(method->span);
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
        if (!field.isStatic && !field.initializer && !field.isOptional) {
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
        const std::string &name = static_cast<const IdentifierExpression &>(*member.object).name;
        if (const EnumStatement *enumeration = typeNamed(name, member.object->span).enumeration) {
          return enumType(*enumeration);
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

  void checkOverload(const FunctionStatement &overload, const FunctionStatement &function) {
    size_t count = overload.parameters.size();
    for (size_t index = count; index < function.parameters.size(); index++) {
      if (!function.parameters[index].defaultValue) {
        throw CompileError(overload.span, "the body needs parameter '" + function.parameters[index].name + "' too");
      }
    }
    if (count > function.parameters.size()) {
      throw CompileError(overload.span, "the body takes fewer parameters than this signature");
    }
    for (size_t index = 0; index < count; index++) {
      Type given = overload.parameters[index].type;
      Type wanted = function.parameters[index].type;
      if (!satisfies(given, wanted) && !isPartOf(given, wanted)) {
        throw CompileError(overload.parameters[index].span,
                           "the body takes '" + typeName(wanted) + "' here, not '" + typeName(given) + "'");
      }
    }
  }

  bool isLibraryView(const FunctionStatement &function) const {
    static const std::set<std::string> views = {"dirname", "basename",  "extname",      "exec",        "matchFirst",
                                                "matchAll", "matchText", "splitPattern", "programName", "describeSignal",
                                                "at",       "group",     "groupAt",      "asString",    "header",
                                                "headerName", "headerValue", "method",     "url",         "path",
                                                "query",    "body",      "charAt",       "substring",   "substr",
                                                "trimStart", "trimEnd",  "at"};
    size_t file = function.span.file;
    return program.isLibrary(file) && file != program.prelude && views.contains(function.name) && !returnsStored(function);
  }

  bool isListFunction(const FunctionStatement &function, const std::set<std::string> &names) const {
    return function.owner == nullptr && names.contains(function.name.substr(0, function.name.find('<'))) &&
           sources[function.span.file].path == "<mero:array>";
  }

  static bool returnsStored(const FunctionStatement &function) {
    return function.owner != nullptr && function.owner->name == "JsonValue" &&
           (function.name == "get" || function.name == "at");
  }

  static bool passesValues(const FunctionStatement &function) {
    return function.owner != nullptr &&
           (function.owner->name.starts_with("Thread<") || function.owner->name.starts_with("Channel<"));
  }

  bool isLibraryResult(const FunctionStatement &function) const {
    size_t file = function.span.file;
    if (program.isLibrary(file) && (returnsStored(function) || passesValues(function) || function.returnsFirst)) {
      return false;
    }
    if (isListFunction(function, {"getAt", "find", "findLast", "reduceFirst", "reduceLast", "reduceRight", "reduceTexts", "removeFirst",
                                  "removeLast"})) {
      return false;
    }
    if (function.owner == nullptr && sources[file].path == "<mero:object>") {
      static const std::set<std::string> kept = {"getEntry", "putEntry", "withEntry", "withEntries", "assign"};
      std::string name = function.name.substr(0, function.name.find_first_of("<0123456789"));
      if (kept.contains(name)) {
        return false;
      }
    }
    bool isView = function.returnsView && function.returnType && hasAlternative(*function.returnType, Type::String);
    return program.isLibrary(file) && file != program.prelude && !isView && !function.isNative;
  }

  void prepareSignature(FunctionStatement &function, const FunctionContext *context = nullptr) {
    if (function.isNative && !function.isForeign && !program.isLibrary(function.span.file)) {
      throw CompileError(function.span, "'declare function' only works inside declare module \"c:name\" { ... }");
    }
    function.bindings = bindings;
    function.isPrepared = true;
    function.returnsView = isLibraryView(function);
    function.returnsFirst = isListFunction(function, {"reverse", "fill", "copyWithin"});
    function.keepsFirst = isListFunction(function, {"joined", "keysOf", "valuesOf", "entriesOf"});
    function.freesTotals = isListFunction(function, {"reduceTexts"});
    if (function.owner == nullptr && sources[function.span.file].path == "<mero:object>") {
      function.keepsFirst = function.name.starts_with("assign") ||
                            function.name.starts_with("withEntry<") || function.name.starts_with("withEntries<");
    }
    function.flattens = isListFunction(function, {"flat"});
    if (isListFunction(function, {"withValue"})) {
      function.keepsFrom = 2;
    } else if (isListFunction(function, {"fill", "filled"})) {
      function.keepsFrom = 1;
    } else if (isListFunction(function, {"addAll", "addFirst", "replacePart", "withPart", "joined"})) {
      function.keepsElements = true;
    } else if (function.owner == nullptr && sources[function.span.file].path == "<mero:object>" &&
               (function.name.starts_with("putEntry") || function.name.starts_with("withEntry<"))) {
      function.keepsFrom = 2;
    } else if (function.name.starts_with("recordFrom<") && sources[function.span.file].path == "<mero:object>") {
      function.keepsElements = true;
    }
    function.consumesElements =
        isListFunction(function, {"flat", "includes", "indexOf", "lastIndexOf", "findLastIndex"});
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
    if (function.isForeign) {
      checkForeignSignature(function);
    }
    for (const std::unique_ptr<FunctionStatement> &overload : function.overloads) {
      prepareSignature(*overload);
      checkOverload(*overload, function);
    }
  }

  static bool isForeignValue(Type type) {
    if (type.kind == TypeKind::Union) {
      Type plain = withoutNullish(type);
      return plain.kind == TypeKind::Pointer && !hasAlternative(type, Type::Undefined);
    }
    return type == Type::Boolean || isNumeric(type) || type.kind == TypeKind::Pointer ||
           (type.kind == TypeKind::Enum && !type.enumeration->isText);
  }

  static bool isForeignField(Type type) {
    if (type.kind == TypeKind::FixedArray) {
      return isForeignField(*type.element);
    }
    return isForeignValue(type) || isStruct(type);
  }

  static bool isForeignCallback(Type type) {
    if (type.kind != TypeKind::Function) {
      return false;
    }
    const Signature &signature = *type.signature;
    return std::all_of(signature.parameters.begin(), signature.parameters.end(), isForeignValue) &&
           (signature.result == Type::Void || isForeignValue(signature.result));
  }

  static void failForeign(Type type, Span span, const std::string &purpose) {
    std::string message = "'" + typeName(type) + "' cannot be " + purpose;
    if (type == Type::String || (type.kind == TypeKind::Union && withoutNullish(type) == Type::String)) {
      message += ", use CString";
    } else if (type.kind == TypeKind::Array || type.kind == TypeKind::Slice) {
      message += ", use Pointer<" + typeName(*type.element) + ">";
    }
    throw CompileError(span, message);
  }

  static void checkForeignSignature(const FunctionStatement &function) {
    for (const Parameter &parameter : function.parameters) {
      Type plain = withoutNullish(parameter.type);
      if (!isForeignValue(parameter.type) && !isForeignCallback(plain)) {
        failForeign(parameter.type, parameter.span, "passed to a C function");
      }
    }
    if (*function.returnType != Type::Void && !isForeignValue(*function.returnType)) {
      failForeign(*function.returnType, function.returnTypeNode->span, "returned by a C function");
    }
  }

  bool isBuiltInName(const TypeNode &node, const std::string &name) const {
    return node.kind == TypeNodeKind::Named && node.name == name && !typeNamed(name, node.span).exists();
  }

  static bool isByte(Type type) {
    return type == Type::Unumber8 || type == Type::Number8;
  }

  static bool fitsPointer(Type source, Type target) {
    const Type &element = *target.element;
    if (source == Type::String) {
      return isByte(element) || element == Type::Void;
    }
    if (!isSequence(source) && source.kind != TypeKind::Pointer) {
      return false;
    }
    return *source.element == element || element == Type::Void || (isByte(*source.element) && isByte(element));
  }

  void passForeign(ExpressionPointer &argument, Type target) {
    if (argument->kind == ExpressionKind::Spread) {
      throw CompileError(argument->span, "'...' cannot be used in a call to a C function");
    }
    Type plain = withoutNullish(target);
    if (argument->kind == ExpressionKind::Array && plain.kind == TypeKind::Pointer && *plain.element != Type::Void) {
      Type list = sequenceOf(TypeKind::Array, *plain.element);
      checkExpression(argument, &list);
      coerce(argument, list);
      return;
    }
    if (plain.kind == TypeKind::Function) {
      checkExpression(argument, &plain);
      if (isNullish(argument->type) && plain != target) {
        return;
      }
      coerce(argument, plain);
      bool isDirect = argument->kind == ExpressionKind::Function ||
                      (argument->kind == ExpressionKind::Identifier &&
                       static_cast<const IdentifierExpression &>(*argument).function != nullptr);
      if (!isDirect) {
        throw CompileError(argument->span, "a C function can only be given a function by its name or written right here");
      }
      return;
    }
    checkExpression(argument, &target);
    if (plain.kind != TypeKind::Pointer) {
      coerce(argument, target);
      return;
    }
    if (literalBase(argument->type)) {
      decay(argument);
    }
    Type source = argument->type;
    bool canBeNull = hasAlternative(target, Type::Null);
    if (source == Type::Null && canBeNull) {
      return;
    }
    if (source.kind == TypeKind::Union && canBeNull && isForeignValue(source)) {
      source = withoutNullish(source);
    }
    if (!fitsPointer(source, plain)) {
      coerce(argument, target);
    }
  }

  void passVariadic(ExpressionPointer &argument) {
    checkExpression(argument);
    if (literalBase(argument->type)) {
      decay(argument);
    }
    if (isAdaptable(*argument) && argument->constant && argument->constant->isInteger) {
      Type target = Type::Number32;
      if (!constantFits(*argument->constant, target)) {
        target = Type::Number64;
      }
      coerce(argument, target);
      return;
    }
    Type type = argument->type;
    if (type != Type::String && type != Type::Null && !isForeignValue(type)) {
      failForeign(type, argument->span, "passed to a C function");
    }
  }

  Type resolveForeignCall(CallExpression &call, FunctionStatement &function) {
    if (!call.typeArguments.empty()) {
      throw CompileError(call.span, "'" + function.name + "' does not take type arguments");
    }
    size_t count = function.parameters.size();
    if (call.arguments.size() < count || (call.arguments.size() > count && !function.isVariadic)) {
      std::string shown = std::to_string(count);
      if (function.isVariadic) {
        shown = "at least " + shown;
      }
      if (count == 1) {
        shown += " argument";
      } else {
        shown += " arguments";
      }
      throw CompileError(call.span, "'" + function.name + "' takes " + shown + " but got " +
                                        std::to_string(call.arguments.size()));
    }
    for (size_t index = 0; index < call.arguments.size(); index++) {
      if (index < count) {
        passForeign(call.arguments[index], function.parameters[index].type);
      } else {
        passVariadic(call.arguments[index]);
      }
    }
    call.callKind = CallKind::Function;
    call.function = &function;
    call.provided = call.arguments.size();
    return *function.returnType;
  }

  void requireTarget(Type pointer, Span span) {
    const Type &element = *pointer.element;
    if (element == Type::Void) {
      throw CompileError(span, "a 'Pointer<void>' does not say what it points to, use cast first");
    }
    if (isStruct(element)) {
      requireComplete(element, span);
      if (element.shape->members.empty()) {
        throw CompileError(span, "the fields of '" + typeName(element) + "' are not known here");
      }
    }
  }

  Type resolvePointerMember(ExpressionPointer &expression) {
    auto &member = static_cast<MemberExpression &>(*expression);
    Type type = member.object->type;
    if (member.property == "address") {
      std::vector<ExpressionPointer> arguments;
      arguments.push_back(std::move(member.object));
      auto call = std::make_unique<CallExpression>(member.span, nullptr, std::move(arguments));
      Type result = useBuiltin(*call, Builtin::AddressOf, Type::Unumber64);
      expression = std::move(call);
      return result;
    }
    if (member.property != "value") {
      throw CompileError(member.span, "'" + member.property + "' does not exist on '" + typeName(type) + "'");
    }
    requireTarget(type, member.span);
    ExpressionPointer start = std::make_unique<NumberExpression>(member.span, constantFromDouble(0));
    checkPosition(start, "an index", true);
    expression = std::make_unique<IndexExpression>(member.span, std::move(member.object), std::move(start));
    return *type.element;
  }

  Type resolvePointerMethod(CallExpression &call, MemberExpression &member) {
    Type type = member.object->type;
    const std::string name = member.property;
    call.arguments.insert(call.arguments.begin(), std::move(member.object));
    if (name == "cast") {
      if (call.typeArguments.size() != 1 || call.arguments.size() != 1) {
        throw CompileError(call.span, "'cast' needs one type, such as cast<number32>()");
      }
      return useBuiltin(call, Builtin::PointerCast, resolvePointer(call.typeArguments[0]));
    }
    if (call.arguments.size() != 2 || (name != "offset" && name != "text" && name != "view")) {
      if (name == "offset" || name == "text" || name == "view") {
        throw CompileError(call.span, "'" + name + "' takes 1 argument");
      }
      throw CompileError(member.span, "'" + name + "' does not exist on '" + typeName(type) + "'");
    }
    checkPosition(call.arguments[1], "a position", true);
    if (name == "text") {
      if (!isByte(*type.element)) {
        throw CompileError(member.span, "'text' only works on CString, not on '" + typeName(type) + "'");
      }
      call.isFresh = true;
      return useBuiltin(call, Builtin::PointerText, Type::String);
    }
    requireTarget(type, member.span);
    if (name == "offset") {
      return useBuiltin(call, Builtin::PointerOffset, type);
    }
    if (isStruct(*type.element)) {
      throw CompileError(member.span, "'view' does not work for C structs, use an index instead");
    }
    return useBuiltin(call, Builtin::PointerView, sequenceOf(TypeKind::Slice, *type.element));
  }

  Type resolvePointer(const TypeNode &node) {
    bool outer = std::exchange(allowsStruct, true);
    Type element = resolveType(node);
    allowsStruct = outer;
    if (element != Type::Void && !isForeignField(element)) {
      failForeign(element, node.span, "used behind a pointer");
    }
    return sequenceOf(TypeKind::Pointer, element);
  }

  std::optional<Type> resolveForeignType(const TypeNode &node) {
    if (isBuiltInName(node, "Pointer")) {
      if (node.arguments.size() != 1) {
        throw CompileError(node.span, "'Pointer' needs one type, such as Pointer<number32>");
      }
      return resolvePointer(node.arguments[0]);
    }
    if (isBuiltInName(node, "CString")) {
      return sequenceOf(TypeKind::Pointer, Type::Unumber8);
    }
    if (isBuiltInName(node, "CLong")) {
      return program.longType;
    }
    if (isBuiltInName(node, "CSize")) {
      return program.sizeType;
    }
    if (isBuiltInName(node, "CUnsignedLong")) {
      if (program.longType == Type::Number64) {
        return Type::Unumber64;
      }
      return Type::Unumber32;
    }
    return std::nullopt;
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

  void requireComplete(Type type, Span span) {
    if (type.kind != TypeKind::Object || type.shape->isComplete) {
      return;
    }
    if (type.shape->declaration != nullptr) {
      if (type.shape->declaration->state == CheckState::Pending) {
        completeClass(*type.shape->declaration);
      }
    } else if (auto owner = shapeOwners.find(type.shape); owner != shapeOwners.end()) {
      if (owner->second->state == CheckState::Pending) {
        completeType(*owner->second);
      }
    }
    if (!type.shape->isComplete) {
      throw CompileError(span, "'" + typeName(type) + "' is still being declared, so its properties are not known here");
    }
  }

  Type keysOf(Type type, Span span) {
    if (type.kind != TypeKind::Object) {
      throw CompileError(span, "'keyof' needs an object type, not '" + typeName(type) + "'");
    }
    requireComplete(type, span);
    std::vector<Type> keys;
    for (const Member &member : type.shape->members) {
      if (member.access == Access::Public) {
        keys.push_back(textLiteral(member.name));
      }
    }
    return unionOf(keys);
  }

  Type propertyType(Type type, Type key, Span span) {
    if (type.kind == TypeKind::Union) {
      std::vector<Type> results;
      for (Type member : type.alternatives->members) {
        results.push_back(propertyType(member, key, span));
      }
      return unionOf(results);
    }
    bool isNumber = isNumeric(widenLiteral(key));
    if (isSequence(type) && isNumber) {
      return *type.element;
    }
    if (type.kind == TypeKind::Tuple && isNumber) {
      const std::vector<Type> &elements = type.alternatives->members;
      if (key.kind != TypeKind::Literal) {
        return unionOf(elements);
      }
      double position = key.literal->number;
      if (position >= 0 && position < static_cast<double>(elements.size()) && std::trunc(position) == position) {
        return elements[static_cast<size_t>(position)];
      }
    }
    if (key == textLiteral("length") && (isSequence(type) || type.kind == TypeKind::Tuple || type == Type::String)) {
      return Type::Number;
    }
    if (type.kind == TypeKind::Object && key.kind == TypeKind::Literal && key.literal->base == Type::String) {
      requireComplete(type, span);
      const Member *found = findMember(*type.shape, key.literal->text);
      if (found != nullptr && found->access == Access::Public) {
        return typeOfMember(*found, span);
      }
    }
    throw CompileError(span, "'" + typeName(type) + "' has no property '" + typeName(key) + "'");
  }

  Type resolveAccess(const TypeNode &node) {
    Type owner = resolveType(node.arguments[0]);
    std::vector<Type> results;
    for (Type key : alternativesOf(resolveType(node.arguments[1]))) {
      results.push_back(propertyType(owner, key, node.span));
    }
    return unionOf(results);
  }

  static Type withoutUndefined(Type type) {
    std::vector<Type> kept;
    for (Type member : alternativesOf(type)) {
      if (member != Type::Undefined) {
        kept.push_back(member);
      }
    }
    return unionOf(kept);
  }

  std::shared_ptr<const std::map<std::string, Type>> bindingsWith(const std::string &name, Type type) const {
    std::map<std::string, Type> known;
    if (bindings) {
      known = *bindings;
    }
    known[name] = type;
    return std::make_shared<const std::map<std::string, Type>>(std::move(known));
  }

  Type resolveMapped(const TypeNode &node) {
    const TypeNode &value = node.arguments[1];
    std::optional<Type> source;
    bool keepsKey = value.kind == TypeNodeKind::Access && value.arguments[1].kind == TypeNodeKind::Named &&
                    value.arguments[1].name == node.name;
    if (keepsKey) {
      source = resolveType(value.arguments[0]);
    } else if (node.arguments[0].kind == TypeNodeKind::KeyOf) {
      source = resolveType(node.arguments[0].arguments[0]);
    }
    if (source && node.arguments[0].kind == TypeNodeKind::KeyOf && source->kind != TypeKind::Object) {
      if (keepsKey && node.readonlyChange >= 0) {
        if (node.readonlyChange > 0) {
          return readonlyOf(*source);
        }
        return *source;
      }
      throw CompileError(node.span, "this kind of type does not work on '" + typeName(*source) + "' yet");
    }
    Type keys = resolveType(node.arguments[0]);
    Shape *shape = createShape("");
    for (Type key : alternativesOf(keys)) {
      if (key == Type::String || isNumeric(key)) {
        BindingScope environment(*this, bindingsWith(node.name, key));
        return recordOf(resolveType(value), node.span);
      }
      if (key.kind != TypeKind::Literal || key.literal->base == Type::Boolean) {
        throw CompileError(node.span, "'" + typeName(key) + "' cannot be a property name");
      }
      BindingScope environment(*this, bindingsWith(node.name, key));
      std::vector<Type> names = {key};
      if (node.arguments.size() > 2) {
        names = alternativesOf(resolveType(node.arguments[2]));
      }
      const Member *origin = nullptr;
      if (source && source->kind == TypeKind::Object) {
        requireComplete(*source, node.span);
        origin = findMember(*source->shape, literalText(key));
      }
      Member member;
      member.type = resolveType(value);
      if (origin != nullptr) {
        member.isReadonly = origin->isReadonly;
        member.isOptional = origin->isOptional;
        if (origin->kind == MemberKind::Method && member.type.kind == TypeKind::Function) {
          member.kind = MemberKind::Method;
        }
      }
      if (node.readonlyChange != 0) {
        member.isReadonly = node.readonlyChange > 0;
      }
      if (node.optionalChange < 0) {
        if (member.isOptional) {
          member.type = withoutUndefined(member.type);
        }
        member.isOptional = false;
      }
      member.isOptional = member.isOptional || node.optionalChange > 0;
      if (member.isOptional) {
        member.type = unionOf({member.type, Type::Undefined});
      }
      if (member.type.kind != TypeKind::Function) {
        member.kind = MemberKind::Field;
      }
      if (member.type == Type::Void) {
        throw CompileError(node.span, "a property cannot have type 'void'");
      }
      for (Type name : names) {
        if (name.kind != TypeKind::Literal) {
          throw CompileError(node.span, "'" + typeName(name) + "' cannot be a property name");
        }
        member.name = literalText(name);
        if (findMember(*shape, member.name) != nullptr) {
          throw CompileError(node.span, "'" + member.name + "' appears twice in this type");
        }
        shape->members.push_back(member);
      }
    }
    completeShape(*shape);
    return objectOf(shape);
  }

  Type recordOf(Type value, Span span) {
    ClassStatement &declaration = *units[program.prelude]->root.symbols.at("Dictionary").declaration;
    return objectOf(instantiateClass(declaration, {value}, span).shape);
  }

  std::optional<Type> recordValue(Type type) const {
    if (type.kind != TypeKind::Object || type.shape->declaration == nullptr) {
      return std::nullopt;
    }
    const ClassStatement &declaration = *type.shape->declaration;
    if (declaration.span.file != program.prelude || !declaration.name.starts_with("Dictionary<") || !declaration.bindings) {
      return std::nullopt;
    }
    return declaration.bindings->at("V");
  }

  bool isUserRecord(const Expression &object) const {
    return !program.isLibrary(object.span.file) && recordValue(object.type).has_value();
  }

  static std::string literalText(Type type) {
    if (type.literal->base == Type::String) {
      return type.literal->text;
    }
    return typeName(type);
  }

  Type resolveTemplateType(const TypeNode &node) {
    std::vector<std::string> texts = {node.texts[0]};
    for (size_t index = 0; index < node.arguments.size(); index++) {
      std::vector<std::string> longer;
      for (Type member : alternativesOf(resolveType(node.arguments[index]))) {
        if (member == Type::Boolean) {
          for (const std::string &text : texts) {
            longer.push_back(text + "true" + node.texts[index + 1]);
            longer.push_back(text + "false" + node.texts[index + 1]);
          }
          continue;
        }
        if (member.kind != TypeKind::Literal && !isNullish(member)) {
          throw CompileError(node.span, "a template type with '" + typeName(member) + "' in it is not supported yet");
        }
        std::string part = typeName(member);
        if (member.kind == TypeKind::Literal) {
          part = literalText(member);
        }
        for (const std::string &text : texts) {
          longer.push_back(text + part + node.texts[index + 1]);
        }
      }
      if (longer.size() > 10000) {
        throw CompileError(node.span, "this template type has too many possible values");
      }
      texts = std::move(longer);
    }
    std::vector<Type> results;
    for (const std::string &text : texts) {
      results.push_back(textLiteral(text));
    }
    return unionOf(results);
  }

  Type intersect(Type left, Type right, Span span) {
    if (left == right) {
      return left;
    }
    if (left.kind == TypeKind::Union || right.kind == TypeKind::Union) {
      std::vector<Type> results;
      for (Type first : alternativesOf(left)) {
        for (Type second : alternativesOf(right)) {
          results.push_back(intersect(first, second, span));
        }
      }
      return unionOf(results);
    }
    if (left.kind == TypeKind::Literal && left.literal->base == right) {
      return left;
    }
    if (right.kind == TypeKind::Literal && right.literal->base == left) {
      return right;
    }
    if (left.kind != TypeKind::Object || right.kind != TypeKind::Object) {
      bool isObject = left.kind == TypeKind::Object || right.kind == TypeKind::Object;
      bool isFunction = left.kind == TypeKind::Function || right.kind == TypeKind::Function;
      if (isFunction || (isObject && left != Type::Never && right != Type::Never && !isNullish(left) && !isNullish(right))) {
        throw CompileError(span, "'" + typeName(left) + "' and '" + typeName(right) + "' cannot be combined yet");
      }
      return Type::Never;
    }
    for (Type side : {left, right}) {
      if (side.shape->declaration != nullptr) {
        throw CompileError(span, "'" + typeName(side) + "' is a class, so it cannot be combined with '&' yet");
      }
      requireComplete(side, span);
    }
    Shape *shape = createShape("");
    shape->members = left.shape->members;
    for (const Member &member : right.shape->members) {
      auto existing = std::find_if(shape->members.begin(), shape->members.end(),
                                   [&](const Member &candidate) { return candidate.name == member.name; });
      if (existing == shape->members.end()) {
        shape->members.push_back(member);
        continue;
      }
      existing->type = intersect(existing->type, member.type, span);
      existing->isOptional = existing->isOptional && member.isOptional;
      existing->isReadonly = existing->isReadonly && member.isReadonly;
      if (existing->type == Type::Never || existing->kind != member.kind) {
        throw CompileError(span, "'" + member.name + "' has different types in '" + typeName(left) + "' and '" +
                                     typeName(right) + "'");
      }
    }
    completeShape(*shape);
    return objectOf(shape);
  }

  static void collectInferred(const TypeNode &node, std::vector<TypeParameter> &parameters) {
    if (node.kind == TypeNodeKind::Infer) {
      TypeParameter parameter;
      parameter.span = node.span;
      parameter.name = node.name;
      parameters.push_back(std::move(parameter));
    }
    for (const TypeNode &argument : node.arguments) {
      collectInferred(argument, parameters);
    }
    for (const TypeMember &member : node.members) {
      collectInferred(member.type, parameters);
    }
  }

  Type resolveConditional(const TypeNode &node) {
    const TypeNode &checked = node.arguments[0];
    Type type = resolveType(checked);
    bool isParameter = checked.kind == TypeNodeKind::Named && bindings && bindings->contains(checked.name);
    if (isParameter && (type.kind == TypeKind::Union || type == Type::Never)) {
      std::vector<Type> results;
      for (Type member : alternativesOf(type)) {
        BindingScope environment(*this, bindingsWith(checked.name, member));
        results.push_back(chooseBranch(node, member));
      }
      return unionOf(results);
    }
    return chooseBranch(node, type);
  }

  Type chooseBranch(const TypeNode &node, Type type) {
    instanceDepth++;
    if (instanceDepth > 100) {
      throw CompileError(node.span, "this type never stops referring to itself");
    }
    Blueprint blueprint;
    collectInferred(node.arguments[1], blueprint.parameters);
    Inference inference{blueprint, {}, {}, 0};
    if (bindings) {
      inference.known = *bindings;
    }
    for (const TypeParameter &parameter : blueprint.parameters) {
      inference.known.erase(parameter.name);
    }
    infer(inference, node.arguments[1], type, false);
    bool isMatch = true;
    for (const TypeParameter &parameter : blueprint.parameters) {
      isMatch = isMatch && inference.known.contains(parameter.name);
    }
    BindingScope environment(*this, std::make_shared<const std::map<std::string, Type>>(inference.known));
    isMatch = isMatch && satisfies(type, resolveType(node.arguments[1]));
    Type result = Type::Never;
    if (isMatch) {
      result = resolveType(node.arguments[2]);
    } else {
      result = resolveType(node.arguments[3]);
    }
    instanceDepth--;
    return result;
  }

  Type resolveTypeOf(const TypeNode &node) {
    if (node.name == completionName) {
      suggestNames();
      failSilently(node.span);
    }
    const Symbol *symbol = lookup(node.name);
    if (symbol != nullptr && symbol->variable == nullptr && symbol->function == nullptr) {
      prepareGlobal(node.name, node.span.file);
      symbol = lookup(node.name);
    }
    if (symbol != nullptr && symbol->variable != nullptr && symbol->variable->type != Type::Void) {
      symbol->variable->uses++;
      noteVariable(node.span, *symbol->variable);
      return symbol->variable->type;
    }
    if (symbol != nullptr && symbol->function != nullptr && !symbol->function->generic) {
      noteFunction(node.span, *symbol->function);
      return typeOfFunction(*symbol->function, node.span);
    }
    if (symbol == nullptr) {
      throw CompileError(node.span, "cannot find '" + node.name + "'");
    }
    throw CompileError(node.span, "the type of '" + node.name + "' is not known here yet");
  }

  std::optional<Type> resolveFunctionPart(const TypeNode &node) {
    bool isResult = node.name == "ReturnType";
    if ((!isResult && node.name != "Parameters") || node.arguments.size() != 1) {
      return std::nullopt;
    }
    std::vector<Type> results;
    for (Type member : alternativesOf(resolveType(node.arguments[0]))) {
      if (member.kind != TypeKind::Function) {
        throw CompileError(node.span, "'" + node.name + "' needs a function type, not '" + typeName(member) + "'");
      }
      if (isResult) {
        results.push_back(member.signature->result);
      } else {
        results.push_back(tupleOf(member.signature->parameters));
      }
    }
    return unionOf(results);
  }

  Type resolveTuple(const TypeNode &node) {
    std::vector<Type> elements;
    for (const TypeNode &argument : node.arguments) {
      elements.push_back(resolveType(argument));
      if (elements.back() == Type::Void || elements.back().kind == TypeKind::FixedArray) {
        throw CompileError(argument.span, "'" + typeName(elements.back()) + "' cannot be part of a tuple yet");
      }
    }
    return tupleOf(std::move(elements));
  }

  Type resolveType(const TypeNode &node) {
    switch (node.kind) {
    case TypeNodeKind::Tuple:
      return resolveTuple(node);
    case TypeNodeKind::Readonly: {
      Type type = resolveType(node.arguments[0]);
      if (type.kind != TypeKind::Array && type.kind != TypeKind::Tuple) {
        throw CompileError(node.span, "'readonly' here needs an array or a tuple, not '" + typeName(type) + "'");
      }
      return readonlyOf(type);
    }
    case TypeNodeKind::Intersection: {
      Type result = resolveType(node.arguments[0]);
      for (size_t index = 1; index < node.arguments.size(); index++) {
        result = intersect(result, resolveType(node.arguments[index]), node.arguments[index].span);
      }
      return result;
    }
    case TypeNodeKind::KeyOf:
      return keysOf(resolveType(node.arguments[0]), node.span);
    case TypeNodeKind::Access:
      return resolveAccess(node);
    case TypeNodeKind::Mapped:
      return resolveMapped(node);
    case TypeNodeKind::Conditional:
      return resolveConditional(node);
    case TypeNodeKind::Template:
      return resolveTemplateType(node);
    case TypeNodeKind::TypeOf:
      return resolveTypeOf(node);
    case TypeNodeKind::Length:
      return numberLiteral(static_cast<double>(node.length));
    case TypeNodeKind::Infer:
      if (bindings) {
        if (auto bound = bindings->find(node.name); bound != bindings->end()) {
          return bound->second;
        }
      }
      throw CompileError(node.span, "'infer' is only allowed after 'extends' in a conditional type");
    default:
      break;
    }
    if (node.kind == TypeNodeKind::Object) {
      return resolveObjectType(node);
    }
    if (node.kind == TypeNodeKind::Function) {
      return resolveFunctionType(node);
    }
    if (node.kind == TypeNodeKind::Literal) {
      return node.literal;
    }
    if (node.kind == TypeNodeKind::Union) {
      std::vector<Type> members;
      for (const TypeNode &argument : node.arguments) {
        members.push_back(resolveType(argument));
        if (members.back() == Type::Void || members.back().kind == TypeKind::FixedArray) {
          throw CompileError(argument.span, "'" + typeName(members.back()) + "' cannot be part of a union yet");
        }
      }
      return unionOf(members);
    }
    if (bindings && node.kind == TypeNodeKind::Named) {
      if (auto bound = bindings->find(node.name); bound != bindings->end()) {
        if (!node.arguments.empty()) {
          throw CompileError(node.span, "'" + node.name + "' does not take type arguments");
        }
        return bound->second;
      }
    }
    if (node.name == "undefined") {
      return Type::Undefined;
    }
    if (node.name == "never") {
      return Type::Never;
    }
    if (node.name == "IteratorResult" && !node.arguments.empty() && node.arguments.size() <= 2) {
      Type value = resolveType(node.arguments[0]);
      Type result = Type::Undefined;
      if (node.arguments.size() == 2) {
        result = resolveType(node.arguments[1]);
      }
      if (value == Type::Void) {
        value = Type::Undefined;
      }
      if (result == Type::Void) {
        result = Type::Undefined;
      }
      return stepOf(value, result);
    }
    if (node.name == "ReadonlyArray" && node.arguments.size() == 1) {
      return readonlyOf(sequenceOf(TypeKind::Array, resolveElement(node.arguments[0])));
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
    if (std::optional<Type> instance = resolveInstance(node)) {
      return *instance;
    }
    if (std::optional<Type> foreign = resolveForeignType(node)) {
      return *foreign;
    }
    std::optional<Type> type = typeFromName(node.name);
    Entity found = typeNamed(node.name, node.span);
    if (!found.namesType()) {
      if (std::optional<Type> part = resolveFunctionPart(node)) {
        return *part;
      }
    }
    if (found.declaration != nullptr) {
      type = objectOf(found.declaration->shape);
    } else if (found.enumeration != nullptr) {
      type = enumType(*found.enumeration);
    } else if (found.type != nullptr) {
      if (found.type->shape != nullptr) {
        type = objectOf(found.type->shape);
      } else {
        completeType(*found.type);
        type = found.type->resolved;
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
    if (isStruct(*type) && !allowsStruct) {
      throw CompileError(node.span, "'" + node.name + "' is a C struct, so use Pointer<" + node.name + ">");
    }
    return *type;
  }

  struct BindingScope {
    BindingScope(Checker &checker, Bindings inner) : checker(checker), outer(std::exchange(checker.bindings, inner)) {}

    ~BindingScope() {
      checker.bindings = std::move(outer);
    }

    BindingScope(const BindingScope &) = delete;
    BindingScope &operator=(const BindingScope &) = delete;

    Checker &checker;
    Bindings outer;
  };

  static std::string instanceName(const std::string &name, const std::vector<Type> &arguments) {
    std::string text = name + "<";
    for (size_t index = 0; index < arguments.size(); index++) {
      if (index > 0) {
        text += ", ";
      }
      text += typeName(arguments[index]);
    }
    return text + ">";
  }

  bool satisfies(Type type, Type wanted) {
    if (isPartOf(type, wanted) || widensTo(type, wanted)) {
      return true;
    }
    for (Type member : alternativesOf(type)) {
      bool isFound = false;
      for (Type candidate : alternativesOf(wanted)) {
        bool isShape = member.kind == TypeKind::Object && candidate.kind == TypeKind::Object &&
                       !conversionProblem(*member.shape, *candidate.shape);
        isFound = isFound || isShape || isPartOf(member, candidate) || widensTo(member, candidate);
      }
      if (!isFound) {
        return false;
      }
    }
    return true;
  }

  std::vector<Type> finishArguments(const Blueprint &blueprint, const std::string &name,
                                    std::map<std::string, Type> known, Span span) {
    std::vector<Type> result;
    for (const TypeParameter &parameter : blueprint.parameters) {
      BindingScope environment(*this, std::make_shared<const std::map<std::string, Type>>(known));
      if (!known.contains(parameter.name)) {
        if (!parameter.fallback) {
          throw CompileError(span, "cannot tell what '" + parameter.name + "' is here, write it as " + name + "<...>");
        }
        known[parameter.name] = resolveType(*parameter.fallback);
      }
      result.push_back(known[parameter.name]);
    }
    BindingScope environment(*this, std::make_shared<const std::map<std::string, Type>>(known));
    for (const TypeParameter &parameter : blueprint.parameters) {
      Type type = known[parameter.name];
      if (type == Type::Void && &blueprint == program.promise) {
        result[static_cast<size_t>(&parameter - blueprint.parameters.data())] = Type::Undefined;
      } else if (type == Type::Void) {
        throw CompileError(span, "'" + parameter.name + "' cannot be 'void'");
      }
      if (parameter.constraint) {
        Type wanted = resolveType(*parameter.constraint);
        if (!satisfies(type, wanted)) {
          throw CompileError(span, "'" + typeName(type) + "' cannot be used for '" + parameter.name + "', which needs '" +
                                       typeName(wanted) + "'");
        }
      }
    }
    for (const char *collection : {"Map", "Set"}) {
      if (units[program.prelude]->classes.at(collection)->generic.get() == &blueprint) {
        requireKey(result[0], span);
      }
    }
    return result;
  }

  std::vector<Type> resolveArguments(const Blueprint &blueprint, const std::string &name,
                                     const std::vector<TypeNode> &nodes, Span span) {
    if (nodes.size() > blueprint.parameters.size()) {
      throw CompileError(span, "'" + name + "' takes " + std::to_string(blueprint.parameters.size()) +
                                   " type arguments but got " + std::to_string(nodes.size()));
    }
    std::map<std::string, Type> known;
    for (size_t index = 0; index < nodes.size(); index++) {
      known[blueprint.parameters[index].name] = resolveType(nodes[index]);
    }
    return finishArguments(blueprint, name, std::move(known), span);
  }

  static Statement *findInstance(const Blueprint &blueprint, const std::vector<Type> &arguments) {
    for (const auto &[known, statement] : blueprint.instances) {
      if (known == arguments) {
        return statement;
      }
    }
    return nullptr;
  }

  template <typename Result>
  Result &createInstance(Blueprint &blueprint, const std::string &name, const std::vector<Type> &arguments,
                         const Bindings &outer, Span span) {
    std::string shown = instanceName(name, arguments);
    auto nesting = std::count_if(shown.begin(), shown.end(), [](char character) {
      return character == '<' || character == '[';
    });
    if (instanceDepth > 100 || nesting > 200 || shown.size() > 5000) {
      throw CompileError(span, "'" + blueprint.parameters[0].name + "' keeps growing here, so '" + name +
                                   "' would need endless versions");
    }
    program.instances.push_back(blueprint.create());
    auto &result = static_cast<Result &>(*program.instances.back());
    std::map<std::string, Type> known;
    if (outer) {
      known = *outer;
    }
    for (size_t index = 0; index < arguments.size(); index++) {
      known[blueprint.parameters[index].name] = arguments[index];
    }
    result.generic = nullptr;
    result.name = shown;
    result.bindings = std::make_shared<const std::map<std::string, Type>>(std::move(known));
    blueprint.instances.emplace_back(arguments, &result);
    return result;
  }

  template <typename Action> void placeErrors(Span span, Action action) const {
    try {
      action();
    } catch (const CompileError &error) {
      if (!program.isLibrary(error.span.file) || program.isLibrary(span.file)) {
        throw;
      }
      throw CompileError(span, error.what());
    }
  }

  ClassStatement &instantiateClass(ClassStatement &declaration, const std::vector<Type> &arguments, Span span) {
    ClassStatement *result = nullptr;
    placeErrors(span, [&]() { result = &instantiateClass(declaration, arguments); });
    return *result;
  }

  ClassStatement &instantiateClass(ClassStatement &declaration, const std::vector<Type> &arguments) {
    if (Statement *known = findInstance(*declaration.generic, arguments)) {
      return static_cast<ClassStatement &>(*known);
    }
    auto &result = createInstance<ClassStatement>(*declaration.generic, declaration.name, arguments, nullptr,
                                                  declaration.span);
    result.shape = createShape(result.name);
    result.shape->declaration = &result;
    result.shape->origin = declaration.generic.get();
    result.shape->arguments = arguments;
    program.classes.push_back(&result);
    instanceDepth++;
    completeClass(result);
    instanceDepth--;
    return result;
  }

  FunctionStatement &instantiateFunction(FunctionStatement &function, const std::vector<Type> &arguments, Span span) {
    if (Statement *known = findInstance(*function.generic, arguments)) {
      return static_cast<FunctionStatement &>(*known);
    }
    Bindings outer;
    if (function.owner != nullptr) {
      outer = function.owner->bindings;
    }
    auto &result = createInstance<FunctionStatement>(*function.generic, function.name, arguments, outer, span);
    result.owner = function.owner;
    BindingScope environment(*this, result.bindings);
    prepareSignature(result);
    program.functions.push_back(&result);
    return result;
  }

  std::optional<Type> resolveInstance(const TypeNode &node) {
    Entity found = typeNamed(node.name, node.span);
    bool isPromiseClass = found.declaration != nullptr && found.declaration->generic != nullptr &&
                          found.declaration->generic.get() == program.promise;
    if (found.declaration != nullptr && (found.declaration == &generatorClass() || isPromiseClass)) {
      TypeNode plain = node;
      for (TypeNode &argument : plain.arguments) {
        bool isOpen = argument.name == "void" || argument.name == "unknown" || argument.name == "any";
        if (argument.kind == TypeNodeKind::Named && isOpen) {
          argument.name = "undefined";
        }
      }
      return objectOf(
          instantiateClass(*found.declaration,
                           resolveArguments(*found.declaration->generic, node.name, plain.arguments, node.span)).shape);
    }
    if (found.declaration != nullptr && found.declaration->generic) {
      ClassStatement &declaration = *found.declaration;
      return objectOf(
          instantiateClass(declaration, resolveArguments(*declaration.generic, node.name, node.arguments, node.span),
                           node.span).shape);
    }
    if (found.type == nullptr || !found.type->generic) {
      return std::nullopt;
    }
    Blueprint &blueprint = *found.type->generic;
    std::vector<Type> arguments = resolveArguments(blueprint, node.name, node.arguments, node.span);
    auto *instance = static_cast<TypeStatement *>(findInstance(blueprint, arguments));
    if (instance == nullptr) {
      instance = &createInstance<TypeStatement>(blueprint, node.name, arguments, nullptr, node.span);
      if (instance->type.kind == TypeNodeKind::Object) {
        instance->shape = createShape(instance->name);
        shapeOwners[instance->shape] = instance;
        instance->shape->origin = &blueprint;
        instance->shape->arguments = arguments;
      }
    }
    bool isNew = instance->shape == nullptr || instance->state == CheckState::Pending;
    if (isNew) {
      instanceDepth++;
      placeErrors(node.span, [&]() { completeType(*instance); });
      instanceDepth--;
    }
    if (instance->shape != nullptr) {
      return objectOf(instance->shape);
    }
    return instance->resolved;
  }

  struct Inference {
    const Blueprint &blueprint;
    std::map<std::string, Type> known;
    std::set<std::string> adaptable;
    int depth = 0;
  };

  static bool isParameter(const Inference &inference, const std::string &name) {
    for (const TypeParameter &parameter : inference.blueprint.parameters) {
      if (parameter.name == name) {
        return true;
      }
    }
    return false;
  }

  static bool mentions(const Inference &inference, const TypeNode &node, bool onlyUnknown) {
    if (node.kind == TypeNodeKind::Named && node.arguments.empty() && isParameter(inference, node.name)) {
      return !onlyUnknown || !inference.known.contains(node.name);
    }
    for (const TypeNode &argument : node.arguments) {
      if (mentions(inference, argument, onlyUnknown)) {
        return true;
      }
    }
    for (const TypeMember &member : node.members) {
      if (mentions(inference, member.type, onlyUnknown)) {
        return true;
      }
    }
    return false;
  }

  static const void *originOf(const Entity &entity) {
    if (entity.declaration != nullptr) {
      return entity.declaration->generic.get();
    }
    if (entity.type != nullptr) {
      return entity.type->generic.get();
    }
    return nullptr;
  }

  static TypeNode substitute(const TypeNode &node, const std::map<std::string, TypeNode> &replacements) {
    if (node.kind == TypeNodeKind::Named && node.arguments.empty()) {
      auto found = replacements.find(node.name);
      if (found != replacements.end()) {
        return found->second;
      }
    }
    TypeNode result = node;
    if (node.kind == TypeNodeKind::Mapped && replacements.contains(node.name)) {
      std::map<std::string, TypeNode> visible = replacements;
      visible.erase(node.name);
      return substitute(node, visible);
    }
    for (TypeNode &argument : result.arguments) {
      argument = substitute(argument, replacements);
    }
    for (TypeMember &member : result.members) {
      member.type = substitute(member.type, replacements);
    }
    return result;
  }

  std::optional<TypeNode> expandAlias(const TypeNode &node) const {
    if (node.kind != TypeNodeKind::Named || node.arguments.empty()) {
      return std::nullopt;
    }
    const TypeStatement *alias = typeNamed(node.name, node.span).type;
    if (alias == nullptr || !alias->generic) {
      return std::nullopt;
    }
    const std::vector<TypeParameter> &parameters = alias->generic->parameters;
    std::map<std::string, TypeNode> replacements;
    for (size_t index = 0; index < parameters.size(); index++) {
      if (index < node.arguments.size()) {
        replacements[parameters[index].name] = node.arguments[index];
      } else if (parameters[index].fallback) {
        replacements[parameters[index].name] = *parameters[index].fallback;
      }
    }
    return substitute(alias->type, replacements);
  }

  void inferUnion(Inference &inference, const TypeNode &node, Type type) {
    std::vector<Type> rest = alternativesOf(type);
    std::vector<const TypeNode *> open;
    BindingScope environment(*this, std::make_shared<const std::map<std::string, Type>>(inference.known));
    for (const TypeNode &argument : node.arguments) {
      if (mentions(inference, argument, true)) {
        open.push_back(&argument);
        continue;
      }
      Type known = resolveType(argument);
      std::erase_if(rest, [&](Type member) { return isPartOf(member, known); });
    }
    if (rest.empty()) {
      return;
    }
    for (const TypeNode *argument : open) {
      infer(inference, *argument, unionOf(rest), false);
    }
  }

  void infer(Inference &inference, const TypeNode &node, Type type, bool adapts) {
    if (type == Type::Void || isEmptyArray(sequenceOf(TypeKind::Array, type))) {
      return;
    }
    if (node.kind == TypeNodeKind::Union) {
      inferUnion(inference, node, type);
      return;
    }
    if (node.kind == TypeNodeKind::Infer) {
      auto [entry, isNew] = inference.known.try_emplace(node.name, type);
      if (!isNew) {
        entry->second = unionOf({entry->second, type});
      }
      return;
    }
    if (node.kind == TypeNodeKind::Readonly) {
      infer(inference, node.arguments[0], type, false);
      return;
    }
    if (node.kind == TypeNodeKind::Tuple) {
      if (type.kind == TypeKind::Tuple && type.alternatives->members.size() == node.arguments.size()) {
        for (size_t index = 0; index < node.arguments.size(); index++) {
          infer(inference, node.arguments[index], type.alternatives->members[index], false);
        }
      }
      return;
    }
    if (node.kind == TypeNodeKind::Function) {
      if (type.kind != TypeKind::Function) {
        return;
      }
      for (size_t index = 0; index + 1 < node.arguments.size(); index++) {
        if (index < type.signature->parameters.size()) {
          infer(inference, node.arguments[index], type.signature->parameters[index], false);
        }
      }
      infer(inference, node.arguments.back(), type.signature->result, false);
      return;
    }
    if (node.kind == TypeNodeKind::Object) {
      for (const TypeMember &member : node.members) {
        const Member *found = nullptr;
        if (type.kind == TypeKind::Object) {
          found = findMember(*type.shape, member.name);
        }
        if (found == nullptr || found->kind == MemberKind::Accessor) {
          continue;
        }
        if (found->method == nullptr) {
          infer(inference, member.type, found->type, false);
        } else if (!found->method->generic) {
          infer(inference, member.type, typeOfMember(*found, member.span), false);
        }
      }
      return;
    }
    if (node.kind != TypeNodeKind::Named) {
      return;
    }
    if (node.arguments.empty() && isParameter(inference, node.name)) {
      auto known = inference.known.find(node.name);
      bool replaces = known != inference.known.end() && inference.adaptable.contains(node.name) && isNumeric(type);
      if (known != inference.known.end() && !replaces) {
        if (!adapts && widensTo(known->second, type)) {
          known->second = type;
        }
        return;
      }
      inference.known[node.name] = type;
      if (adapts) {
        inference.adaptable.insert(node.name);
      } else {
        inference.adaptable.erase(node.name);
      }
      return;
    }
    if (type.isStep && node.name == "IteratorResult") {
      for (size_t index = 0; index < node.arguments.size(); index++) {
        infer(inference, node.arguments[index], type.element->alternatives->members[index], false);
      }
      return;
    }
    if (isSequence(type) && (node.name == "Array" || node.name == "ReadonlyArray" || node.name == "Slice" ||
                             node.name == "FixedArray")) {
      infer(inference, node.arguments[0], *type.element, false);
      return;
    }
    Entity named = typeNamed(node.name, node.span);
    const void *origin = originOf(named);
    bool isInstance = type.kind == TypeKind::Object &&
                      (type.shape->origin == origin || named.declaration != nullptr);
    if (origin != nullptr && !isInstance && inference.depth < 16) {
      if (std::optional<TypeNode> expanded = expandAlias(node)) {
        inference.depth++;
        infer(inference, *expanded, type, adapts);
        inference.depth--;
      }
      return;
    }
    if (origin == nullptr || !isInstance) {
      return;
    }
    const Shape *shape = type.shape;
    while (shape->origin != origin && shape->declaration != nullptr && shape->declaration->base != nullptr) {
      shape = shape->declaration->base->shape;
    }
    for (size_t index = 0; shape->origin == origin && index < node.arguments.size(); index++) {
      infer(inference, node.arguments[index], shape->arguments[index], false);
    }
  }

  std::optional<TypeNode> functionNode(const TypeNode &node, int depth = 0) const {
    if (node.kind == TypeNodeKind::Function) {
      return node;
    }
    if (depth > 16) {
      return std::nullopt;
    }
    if (std::optional<TypeNode> expanded = expandAlias(node)) {
      return functionNode(*expanded, depth + 1);
    }
    if (node.kind == TypeNodeKind::Union) {
      for (const TypeNode &argument : node.arguments) {
        if (std::optional<TypeNode> found = functionNode(argument, depth + 1)) {
          return found;
        }
      }
    }
    return std::nullopt;
  }

  void inferClosure(Inference &inference, const TypeNode &signature, ExpressionPointer &argument) {
    FunctionContext context;
    {
      BindingScope environment(*this, std::make_shared<const std::map<std::string, Type>>(inference.known));
      for (size_t index = 0; index + 1 < signature.arguments.size(); index++) {
        if (mentions(inference, signature.arguments[index], true)) {
          break;
        }
        context.parameters.push_back(resolveType(signature.arguments[index]));
      }
      if (!mentions(inference, signature.arguments.back(), true)) {
        context.result = resolveType(signature.arguments.back());
      }
    }
    bool pads = context.parameters.size() + 1 == signature.arguments.size();
    static_cast<FunctionExpression &>(*argument).function->isValue = true;
    argument->type = resolveClosure(static_cast<FunctionExpression &>(*argument), &context, pads);
    checkedArguments.insert(argument.get());
    infer(inference, signature, argument->type, false);
  }

  bool wantsLiteral(const Inference &inference, const TypeNode &node) {
    for (const TypeParameter &parameter : inference.blueprint.parameters) {
      if (node.kind != TypeNodeKind::Named || parameter.name != node.name || !parameter.constraint) {
        continue;
      }
      if (parameter.constraint->kind == TypeNodeKind::KeyOf) {
        return true;
      }
      if (mentions(inference, *parameter.constraint, true)) {
        return false;
      }
      BindingScope environment(*this, std::make_shared<const std::map<std::string, Type>>(inference.known));
      return literalBase(resolveType(*parameter.constraint)).has_value();
    }
    return false;
  }

  static bool isTupleNode(const TypeNode &node) {
    return node.kind == TypeNodeKind::Tuple ||
           (node.kind == TypeNodeKind::Readonly && isTupleNode(node.arguments[0]));
  }

  Type checkAgainst(ExpressionPointer &expression, const TypeNode &node) {
    if (checkedArguments.contains(expression.get())) {
      return expression->type;
    }
    if (node.kind == TypeNodeKind::Union) {
      for (const TypeNode &argument : node.arguments) {
        bool isList = argument.name == "Array" || argument.name == "ReadonlyArray";
        if (argument.kind == TypeNodeKind::Tuple || argument.kind == TypeNodeKind::Readonly || isList) {
          return checkAgainst(expression, argument);
        }
      }
    }
    if (expression->kind != ExpressionKind::Array) {
      return checkExpression(expression);
    }
    std::vector<ExpressionPointer> &elements = static_cast<ArrayExpression &>(*expression).elements;
    const TypeNode *list = &node;
    if (node.kind == TypeNodeKind::Readonly) {
      list = &node.arguments[0];
    }
    if (list->kind == TypeNodeKind::Tuple && list->arguments.size() == elements.size()) {
      std::vector<Type> types;
      for (size_t index = 0; index < elements.size(); index++) {
        if (elements[index]->kind == ExpressionKind::Spread) {
          return checkExpression(expression);
        }
        types.push_back(checkAgainst(elements[index], list->arguments[index]));
      }
      expression->type = tupleOf(std::move(types));
      return expression->type;
    }
    if (list->kind == TypeNodeKind::Named && (list->name == "Array" || list->name == "ReadonlyArray") &&
        list->arguments.size() == 1 && isTupleNode(list->arguments[0])) {
      for (ExpressionPointer &element : elements) {
        if (element->kind == ExpressionKind::Array) {
          checkAgainst(element, list->arguments[0]);
          checkedArguments.insert(element.get());
        }
      }
    }
    return checkExpression(expression);
  }

  std::vector<Type> inferArguments(const Blueprint &blueprint, const std::vector<Parameter> &parameters,
                                   std::vector<ExpressionPointer> &arguments, const std::string &name,
                                   const Bindings &outer, Span span) {
    Inference inference{blueprint, {}, {}, 0};
    if (outer) {
      inference.known = *outer;
      for (const TypeParameter &parameter : blueprint.parameters) {
        inference.known.erase(parameter.name);
      }
    }
    auto nodeOf = [&](size_t index) -> const TypeNode * {
      if (parameters.empty()) {
        return nullptr;
      }
      const Parameter &parameter = parameters[std::min(index, parameters.size() - 1)];
      if (!parameter.typeNode || (index >= parameters.size() && !parameter.isRest)) {
        return nullptr;
      }
      if (parameter.isRest && !parameter.typeNode->arguments.empty()) {
        return &parameter.typeNode->arguments[0];
      }
      return &*parameter.typeNode;
    };
    for (bool isClosure : {false, true}) {
      for (size_t index = 0; index < arguments.size(); index++) {
        const TypeNode *node = nodeOf(index);
        ExpressionPointer &argument = arguments[index];
        bool isFunction = argument->kind == ExpressionKind::Function;
        if (node == nullptr || isFunction != isClosure || argument->kind == ExpressionKind::Spread ||
            !mentions(inference, *node, false)) {
          continue;
        }
        if (isFunction) {
          if (checkedArguments.contains(argument.get())) {
            infer(inference, *node, argument->type, false);
          } else if (std::optional<TypeNode> signature = functionNode(*node)) {
            inferClosure(inference, *signature, argument);
          }
          continue;
        }
        if (!mentions(inference, *node, true) && (argument->kind == ExpressionKind::Object || argument->kind == ExpressionKind::Array)) {
          continue;
        }
        Type type = checkAgainst(argument, *node);
        checkedArguments.insert(argument.get());
        if (std::optional<Type> literal = literalOf(*argument); literal && wantsLiteral(inference, *node)) {
          type = *literal;
        }
        infer(inference, *node, type, isAdaptable(*argument));
      }
    }
    return finishArguments(blueprint, name, std::move(inference.known), span);
  }

  FunctionStatement &chooseFunction(CallExpression &call, FunctionStatement &function) {
    if (!function.generic) {
      if (!call.typeArguments.empty()) {
        throw CompileError(call.span, "'" + function.name + "' does not take type arguments");
      }
      return function;
    }
    std::vector<Type> arguments;
    if (!call.typeArguments.empty()) {
      arguments = resolveArguments(*function.generic, function.name, call.typeArguments, call.span);
    } else {
      Bindings outer;
      if (function.owner != nullptr) {
        outer = function.owner->bindings;
      }
      arguments = inferArguments(*function.generic, function.parameters, call.arguments, function.name, outer, call.span);
    }
    return instantiateFunction(function, arguments, call.span);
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
    case StatementKind::Try: {
      const auto &attempt = static_cast<const TryStatement &>(*statement);
      hoistFrom(attempt.body.get());
      hoistFrom(attempt.handler.get());
      hoistFrom(attempt.finalizer.get());
      return;
    }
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
    if (scope->parent == nullptr) {
      variable->isGlobal = true;
      variable->globalIndex = std::numeric_limits<size_t>::max();
    } else {
      currentFunction->hoisted.push_back(variable);
    }
    flow.unassigned.insert(variable);
    variable->span = declarator.span;
    variable->isDeclared = declarator.name[0] != '%';
    declare(declarator.span, declarator.name).variable = variable;
  }

  void reserveFunctions(const std::vector<StatementPointer> &statements) {
    for (const StatementPointer &statement : statements) {
      if (statement->kind == StatementKind::Function) {
        auto &function = static_cast<FunctionStatement &>(*statement);
        if (function.generic) {
          throw CompileError(function.span, "a function with type parameters must be at the top level of the file");
        }
        function.kind = FunctionKind::Closure;
        function.parent = currentFunction;
        prepareSignature(function);
        declare(function.span, function.name).function = &function;
        homes[&function] = scope;
        program.functions.push_back(&function);
        noteFunction(function.nameSpan, function);
      }
    }
  }

  void checkStatements(std::vector<StatementPointer> &statements) {
    reserveFunctions(statements);
    reserveVariables(statements);
    bool wasReachable = flow.isReachable;
    for (StatementPointer &statement : statements) {
      bool isCode = statement->kind != StatementKind::Function && statement->kind != StatementKind::Empty &&
                    statement->kind != StatementKind::Break;
      if (wasReachable && !flow.isReachable && isCode) {
        warn(statement->span, "this code can never run");
        wasReachable = false;
      }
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
    const Symbol *symbol = lookupEntry(name);
    if (symbol != nullptr && symbol->alias != nullptr) {
      if (symbol->alias->isBroken) {
        failSilently({});
      }
      return symbol->alias;
    }
    return symbol;
  }

  const Symbol *lookupEntry(const std::string &name) const {
    if (size_t dot = name.rfind('.'); dot != std::string::npos) {
      const Symbol *owner = lookup(name.substr(0, dot));
      if (owner == nullptr || owner->space == nullptr) {
        return nullptr;
      }
      Visits visits;
      return findExport(*owner->space, name.substr(dot + 1), visits).symbol;
    }
    for (const Scope *candidate = scope; candidate != nullptr; candidate = candidate->parent) {
      auto entry = candidate->symbols.find(name);
      if (entry != candidate->symbols.end()) {
        if (entry->second.isBroken) {
          failSilently({});
        }
        return &entry->second;
      }
    }
    const std::unordered_map<std::string, Symbol> &builtIns = units[program.prelude]->root.symbols;
    if (auto entry = builtIns.find(name); entry != builtIns.end()) {
      return &entry->second;
    }
    if (auto entry = program.globals.find(name); entry != program.globals.end()) {
      const Unit &unit = *units[entry->second];
      auto symbol = unit.root.symbols.find(name);
      if (symbol != unit.root.symbols.end()) {
        return &symbol->second;
      }
      return &unit.self;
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
                      std::move(returnFlow), superCall, isProtected});
    scope = &functionScope;
    currentFunction = &function;
    currentReturns = &returns;
    jumps.clear();
    insideDefer = false;
    flow = Flow();
    returnFlow = unreachable;
    superCall = nullptr;
    isProtected = false;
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
    isProtected = frame.isProtected;
    frames.pop_back();
  }

  static std::string describeFunction(const FunctionStatement &function) {
    if (function.name.empty()) {
      return "this function";
    }
    return "'" + function.name + "'";
  }

  static std::string instanceOf(const FunctionStatement &function) {
    if (function.owner != nullptr && function.owner->bindings) {
      return function.owner->name;
    }
    return function.name;
  }

  void checkFunction(FunctionStatement &function) {
    if (function.state != CheckState::Pending) {
      return;
    }
    try {
      checkFunctionBody(function);
    } catch (CompileError &error) {
      function.isBroken = true;
      function.state = CheckState::Done;
      if (error.isPlaced || error.isSilent || function.kind == FunctionKind::Closure) {
        throw;
      }
      std::string message = error.what();
      if (function.bindings && !function.bindings->empty()) {
        std::string shown = instanceOf(function);
        if (shown.size() > 80) {
          shown = shown.substr(0, shown.find('<')) + "<...>";
        }
        message += " (in " + shown + ")";
      }
      CompileError placed(error.span, message);
      placed.isPlaced = true;
      throw placed;
    }
  }

  void checkFunctionBody(FunctionStatement &function) {
    if (function.isNative) {
      function.state = CheckState::Done;
      return;
    }
    function.state = CheckState::Active;
    BindingScope environment(*this, function.bindings);

    Scope selfScope;
    selfScope.parent = &units[function.span.file]->root;
    size_t known = failures;
    auto home = homes.find(&function);
    if (home != homes.end() && function.kind == FunctionKind::Closure) {
      selfScope.parent = home->second;
    }
    if (function.kind == FunctionKind::Closure && !function.name.empty()) {
      selfScope.symbols[function.name].function = &function;
    }
    Scope functionScope;
    functionScope.parent = &selfScope;
    std::vector<ReturnStatement *> returns;
    if (function.isGenerator && function.returnType) {
      openGenerator(function);
    }
    if (function.isAsync && function.returnType) {
      openAsync(function);
    }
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
      if (parameter.isProperty || function.isGenerator || function.isAsync) {
        parameter.variable->keptUses++;
      }
      if (parameter.isRest && function.isGenerator) {
        throw CompileError(parameter.span, "a generator cannot have a rest parameter yet, pass an array instead");
      }
      if (parameter.isRest && function.isAsync) {
        throw CompileError(parameter.span,
                           "an async function cannot have a rest parameter yet, pass an array instead");
      }
      parameter.variable->span = parameter.span;
      declare(parameter.span, parameter.name).variable = parameter.variable;
      if (parameter.name[0] != '%') {
        parameter.variable->isDeclared = true;
        noteVariable(parameter.span, *parameter.variable);
      }
    }
    if (function.kind == FunctionKind::Initializer) {
      checkFieldInitializers(*function.owner);
    }
    if (function.kind == FunctionKind::Constructor) {
      startConstructor(function);
    }
    hoistVariables(function.body->statements);
    checkStatements(function.body->statements);
    if (function.kind == FunctionKind::Constructor && failures == known) {
      finishConstructor(*function.owner);
    }
    bool completes = flow.isReachable && !function.isAbstract;
    leaveFunction();
    if (failures > known) {
      function.isBroken = true;
      function.state = CheckState::Done;
      if (function.returnType && !function.isGenerator && !function.isAsync) {
        for (ReturnStatement *statement : returns) {
          attempt([&]() { checkReturnValue(*statement, *function.returnType); });
        }
      }
      return;
    }

    if (function.isGenerator) {
      finishGenerator(function, returns, completes);
      function.state = CheckState::Done;
      return;
    }
    if (function.isAsync) {
      finishAsync(function, returns, completes);
      function.state = CheckState::Done;
      return;
    }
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

  ClassStatement &generatorClass() const {
    return *units[program.prelude]->classes.at("Generator");
  }

  void openGenerator(FunctionStatement &function) {
    Type type = *function.returnType;
    std::vector<Type> parts;
    if (type.kind == TypeKind::Object) {
      if (type.shape->origin == generatorClass().generic.get()) {
        parts = type.shape->arguments;
      }
      for (const char *name : {"Iterator", "Iterable", "IterableIterator"}) {
        if (type.shape->origin == units[program.prelude]->types.at(name)->generic.get()) {
          parts = type.shape->arguments;
        }
      }
    }
    if (parts.empty()) {
      throw CompileError(function.span, "a generator returns a Generator, such as Generator<number>, not '" +
                                            typeName(type) + "'");
    }
    parts.resize(3, Type::Undefined);
    function.yieldType = parts[0];
    function.resultType = parts[1];
    function.sentType = parts[2];
    createGenerator(function);
  }

  void createGenerator(FunctionStatement &function) {
    ClassStatement &declaration =
        instantiateClass(generatorClass(), {function.yieldType, function.resultType, function.sentType});
    function.generatorType = objectOf(declaration.shape);
    if (!function.returnType) {
      function.returnType = function.generatorType;
    } else if (*function.returnType != function.generatorType) {
      noteConversion(*declaration.shape, *function.returnType->shape, function.span);
    }
  }

  bool isPromise(Type type) const {
    return type.kind == TypeKind::Object && program.promise != nullptr && type.shape->origin == program.promise;
  }

  Type promiseOf(Type type) {
    if (type == Type::Void) {
      type = Type::Undefined;
    }
    ClassStatement &declaration = *units[program.globals.at("Promise")]->classes.at("Promise");
    return objectOf(instantiateClass(declaration, {type}).shape);
  }

  void openAsync(FunctionStatement &function) {
    if (!isPromise(*function.returnType)) {
      throw CompileError(function.span, "an async function returns a promise, such as Promise<" +
                                            typeName(*function.returnType) + ">");
    }
    function.generatorType = *function.returnType;
    function.resultType = function.returnType->shape->arguments[0];
  }

  void finishAsync(FunctionStatement &function, const std::vector<ReturnStatement *> &returns, bool completes) {
    if (!function.returnType) {
      function.resultType = inferReturnType(returns);
      if (function.resultType == Type::Void) {
        function.resultType = Type::Undefined;
      }
      function.returnType = promiseOf(function.resultType);
      function.generatorType = *function.returnType;
    }
    bool isOptional = hasAlternative(function.resultType, Type::Undefined);
    for (ReturnStatement *statement : returns) {
      if (statement->value && statement->value->type == Type::Void && isOptional) {
        continue;
      }
      if (statement->value) {
        coerce(statement->value, function.resultType);
        coerce(statement->value, unionOf({function.resultType, Type::Undefined}));
      } else if (!isOptional) {
        throw CompileError(statement->span, "this return needs a " + typeName(function.resultType));
      }
    }
    if (completes && !isOptional) {
      throw CompileError(function.span, describeFunction(function) + " must return a " + typeName(function.resultType) +
                                            " on every path");
    }
  }

  std::optional<Type> resolvePromiseCall(CallExpression &call) {
    if (program.promise == nullptr || call.callee->kind != ExpressionKind::Member) {
      return std::nullopt;
    }
    const auto &member = static_cast<const MemberExpression &>(*call.callee);
    if (member.object->kind != ExpressionKind::Identifier) {
      return std::nullopt;
    }
    const Symbol *symbol = lookup(static_cast<const IdentifierExpression &>(*member.object).name);
    if (symbol == nullptr || symbol->declaration == nullptr || symbol->declaration->generic.get() != program.promise) {
      return std::nullopt;
    }
    static const std::map<std::string, std::string> targets = {
        {"all", "promiseAll"}, {"race", "promiseRace"}, {"resolve", "promiseResolve"}, {"reject", "promiseReject"},
        {"allSettled", "promiseAllSettled"}, {"any", "promiseAny"}, {"withResolvers", "promiseWithResolvers"},
    };
    auto target = targets.find(member.property);
    if (target == targets.end()) {
      throw CompileError(member.span, "'Promise." + member.property + "' is not supported yet");
    }
    std::string name = target->second;
    if (name == "promiseAll" && call.arguments.size() == 1 && call.arguments[0]->kind == ExpressionKind::Array) {
      auto &list = static_cast<ArrayExpression &>(*call.arguments[0]);
      bool hasSpread = std::any_of(list.elements.begin(), list.elements.end(), [](const ExpressionPointer &element) {
        return element->kind == ExpressionKind::Spread;
      });
      if (!hasSpread && !list.elements.empty() && list.elements.size() <= 8) {
        name += std::to_string(list.elements.size());
        std::vector<ExpressionPointer> elements = std::move(list.elements);
        call.arguments = std::move(elements);
      }
    }
    if (name == "promiseResolve" && call.arguments.empty()) {
      call.arguments.push_back(std::make_unique<IdentifierExpression>(call.span, "undefined"));
    }
    return resolveFunctionCall(call, libraryFunction("Promise", name));
  }

  std::optional<Type> bodyType;

  Type resolveAwait(AwaitExpression &await, const Type *expected) {
    if (currentFunction != nullptr && !currentFunction->isAsync) {
      throw CompileError(await.span, "'await' needs an async function, so write 'async' before this one");
    }
    size_t sites = keptSites.size();
    std::optional<Type> outerBody = std::exchange(bodyType, std::nullopt);
    if (expected != nullptr && *expected != Type::Void) {
      bodyType = *expected;
    }
    Type type = checkExpression(await.operand);
    bodyType = outerBody;
    if (!isPromise(type)) {
      throw CompileError(await.span, "only a promise can be awaited, not '" + typeName(type) + "'");
    }
    if (await.operand->kind == ExpressionKind::Call) {
      const auto &call = static_cast<const CallExpression &>(*await.operand);
      bool isPassing = call.function != nullptr && (call.function->name.starts_with("promiseRace") ||
                                                    call.function->name.starts_with("promiseResolve"));
      await.isFresh = call.function != nullptr && isLibraryResult(*call.function) && !isPassing;
      for (size_t index = sites; index < keptSites.size(); index++) {
        keptSites[index].isAwaited = keptSites[index].callee == call.function && call.function->isAsync;
      }
    }
    noteValueCall(await.span);
    return type.shape->arguments[0];
  }

  void checkExpressionStatement(ExpressionPointer &expression) {
    bool isVoid = false;
    dropVoid(expression, isVoid);
    markUnused(*expression);
    if (checkExpression(expression) == Type::Never) {
      flow = unreachable;
    }
    if (isVoid && isPromise(expression->type)) {
      detachPromise(expression);
    }
    refuseForgotten(*expression);
  }

  static bool isInternalCall(const Expression &expression, const std::string &name) {
    if (expression.kind != ExpressionKind::Call) {
      return false;
    }
    const auto &call = static_cast<const CallExpression &>(expression);
    return call.callee->kind == ExpressionKind::Identifier && static_cast<const IdentifierExpression &>(*call.callee).name == name;
  }

  static void dropVoid(ExpressionPointer &expression, bool &isVoid) {
    if (!isInternalCall(*expression, "%void")) {
      return;
    }
    auto &call = static_cast<CallExpression &>(*expression);
    isVoid = true;
    ExpressionPointer operand = std::move(call.arguments[0]);
    expression = std::move(operand);
  }

  Type resolveDefault(ExpressionPointer &expression) {
    auto &call = static_cast<CallExpression &>(*expression);
    Span span = call.span;
    std::vector<ExpressionPointer> arguments = std::move(call.arguments);
    ExpressionPointer condition;
    if (arguments.size() == 5) {
      condition = std::make_unique<BinaryExpression>(span, BinaryOperator::Greater, std::move(arguments[3]), std::move(arguments[4]));
    } else {
      std::optional<Type> known = peekType(*arguments[0]);
      if (known && !hasAlternative(*known, Type::Undefined)) {
        expression = std::move(arguments[0]);
        return checkExpression(expression);
      }
      condition = std::make_unique<BinaryExpression>(span, BinaryOperator::NotEqual, std::move(arguments[0]),
                                                     std::make_unique<IdentifierExpression>(span, "undefined"));
    }
    expression = std::make_unique<ConditionalExpression>(span, std::move(condition), std::move(arguments[1]), std::move(arguments[2]));
    return checkExpression(expression);
  }

  void detachPromise(ExpressionPointer &expression) {
    Span span = expression->span;
    checkedArguments.insert(expression.get());
    std::vector<ExpressionPointer> arguments;
    arguments.push_back(std::move(expression));
    auto call = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "detach"),
                                                 std::vector<ExpressionPointer>());
    call->type = callLibrary(*call, libraryFunction("Promise", "detach"), std::move(arguments));
    expression = std::move(call);
  }

  void refuseForgotten(const Expression &expression) const {
    if (isPromise(expression.type)) {
      throw CompileError(expression.span, "nobody waits for this promise, so write 'await' before it, or "
                                          "'detach(...)' around it to let it run on its own");
    }
  }

  static bool isAdaptableNumber(const Expression &expression) {
    return expression.type == Type::Number && isAdaptable(expression);
  }

  void finishGenerator(FunctionStatement &function, const std::vector<ReturnStatement *> &returns, bool completes) {
    if (!function.returnType) {
      std::vector<Type> given;
      bool hasExact = std::any_of(function.yields.begin(), function.yields.end(), [](const YieldExpression *yield) {
        return isNumeric(yield->operand->type) && !isAdaptable(*yield->operand);
      });
      for (const YieldExpression *yield : function.yields) {
        requireElementType(*yield->operand);
        if (!hasExact || !isAdaptableNumber(*yield->operand)) {
          given.push_back(yield->operand->type);
        }
      }
      function.yieldType = unionOf(given);
      if (given.empty()) {
        function.yieldType = Type::Undefined;
      }
      function.resultType = inferReturnType(returns);
      if (function.resultType == Type::Void) {
        function.resultType = Type::Undefined;
      }
      createGenerator(function);
      for (YieldExpression *yield : function.yields) {
        finishYield(function, *yield);
      }
    }
    bool isOptional = hasAlternative(function.resultType, Type::Undefined);
    for (ReturnStatement *statement : returns) {
      if (statement->value) {
        coerce(statement->value, function.resultType);
        coerce(statement->value, unionOf({function.resultType, Type::Undefined}));
      } else if (!isOptional) {
        throw CompileError(statement->span, "this return needs a " + typeName(function.resultType));
      }
    }
    if (completes && !isOptional) {
      throw CompileError(function.span, describeFunction(function) + " must return a " + typeName(function.resultType) +
                                            " on every path");
    }
  }

  void finishYield(const FunctionStatement &function, YieldExpression &yield) {
    coerce(yield.operand, function.yieldType);
    coerce(yield.operand, unionOf({function.yieldType, Type::Undefined}));
  }

  Type resolveYield(YieldExpression &yield) {
    FunctionStatement &function = *currentFunction;
    if (insideDefer) {
      throw CompileError(yield.span, "'yield' cannot be used inside 'defer' or 'finally'");
    }
    if (yield.isDelegate) {
      return resolveDelegate(yield);
    }
    if (function.returnType) {
      checkExpression(yield.operand, &function.yieldType);
      finishYield(function, yield);
    } else {
      if (checkExpression(yield.operand) == Type::Void) {
        throw CompileError(yield.span, "a void value cannot be yielded");
      }
      function.yields.push_back(&yield);
    }
    return function.sentType;
  }

  Type resolveDelegate(YieldExpression &yield) {
    Span span = yield.span;
    auto loop = std::make_shared<ForOfStatement>(span);
    loop->isConst = true;
    loop->nameSpan = span;
    loop->name = "%delegated";
    loop->iterable = std::move(yield.operand);
    auto inner = std::make_unique<YieldExpression>(span, std::make_unique<IdentifierExpression>(span, "%delegated"));
    inner->isUsed = false;
    loop->body = std::make_unique<ExpressionStatement>(span, std::move(inner));
    checkForOf(*loop);
    yield.loop = loop;
    Type result = Type::Undefined;
    if (loop->step) {
      result = loop->step->type.element->alternatives->members[1];
    }
    loop->result = createVariable("%result", result, false);
    return result;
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
    noteThrow(*declaration.initializer, function.span);
    for (const ClassField &field : declaration.fields) {
      if (!field.isStatic && !field.initializer && !field.isOptional) {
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

  void noteThrow(FunctionStatement &function, Span span) {
    if (isProtected || function.isGenerator || function.isAsync) {
      return;
    }
    if (insideDefer) {
      deferredCalls.push_back({&function, span});
    } else if (currentFunction != nullptr) {
      currentFunction->throwingCalls.insert(&function);
    }
  }

  void noteValueCall(Span span) {
    if (isProtected) {
      return;
    }
    if (insideDefer) {
      deferredCalls.push_back({nullptr, span});
    } else if (currentFunction != nullptr) {
      currentFunction->callsValues = true;
    }
  }

  static bool canThrow(const FunctionStatement &function, bool valuesThrow) {
    if (function.throws || (function.callsValues && valuesThrow)) {
      return true;
    }
    auto isThrowing = [](const FunctionStatement *other) { return other->throws && !other->isGenerator && !other->isAsync; };
    if (function.overridden != nullptr && isThrowing(function.overridden)) {
      return true;
    }
    return std::any_of(function.throwingCalls.begin(), function.throwingCalls.end(), isThrowing) ||
           std::any_of(function.overriders.begin(), function.overriders.end(), isThrowing);
  }

  void finishThrows() {
    bool changed = true;
    while (changed) {
      changed = false;
      for (FunctionStatement *function : program.functions) {
        if (!function->throws && canThrow(*function, program.valuesThrow)) {
          function->throws = true;
          changed = true;
        }
        if (function->throws && (function->isValue || function->isGenerator || function->isAsync) && !program.valuesThrow) {
          program.valuesThrow = true;
          changed = true;
        }
      }
    }
    for (FunctionStatement *function : program.functions) {
      function->throws = function->throws && !function->isGenerator && !function->isAsync;
    }
    for (const FunctionStatement *function : program.functions) {
      if (function->throws && function->kind == FunctionKind::Method && function->name == "dispose") {
        throw CompileError(function->span, "'dispose' cannot throw, so catch the error inside it");
      }
    }
    for (const DeferredCall &call : deferredCalls) {
      bool throws = program.valuesThrow;
      if (call.function != nullptr) {
        throws = call.function->throws;
      }
      if (throws) {
        throw CompileError(call.span, "this call can throw, so it needs a 'try' and 'catch' inside this block");
      }
    }
  }

  static void noteBorrowed(const Expression &expression) {
    if (expression.kind == ExpressionKind::Identifier) {
      Variable *variable = static_cast<const IdentifierExpression &>(expression).variable;
      if (variable != nullptr) {
        variable->borrowedUses++;
      }
    }
  }

  void finishBorrows() {
    std::unordered_map<const Variable *, Parameter *> owners;
    for (FunctionStatement *function : program.functions) {
      if (function->kind != FunctionKind::Constructor || !derivesFrom(function->owner, program.errorClass)) {
        continue;
      }
      for (Parameter &parameter : function->parameters) {
        const Variable &variable = *parameter.variable;
        if (parameter.type == Type::String && !parameter.isProperty && !variable.isMutated &&
            variable.uses == variable.borrowedUses) {
          parameter.isBorrowed = true;
          owners[&variable] = &parameter;
        }
      }
    }
    bool changed = true;
    while (changed) {
      changed = false;
      for (const ForwardedText &text : forwardedTexts) {
        auto owner = owners.find(text.variable);
        if (owner != owners.end() && owner->second->isBorrowed &&
            !text.constructor->parameters[text.index].isBorrowed) {
          owner->second->isBorrowed = false;
          changed = true;
        }
      }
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
    if (function.isBroken) {
      failSilently(span);
    }
    if (function.state == CheckState::Active) {
      throw CompileError(span, "'" + function.name + "' calls itself, so it needs a return type");
    }
    checkFunction(function);
    if (!function.returnType) {
      failSilently(span);
    }
  }

  Type typeOfFunction(FunctionStatement &function, Span span) {
    if (isEarly) {
      prepareFunction(function);
    }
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
    for (const FunctionStatement *function : program.functions) {
      if (function->isGenerator && !function->captures.empty()) {
        throw CompileError(function->span, "a generator cannot use '" + function->captures[0]->name +
                                               "' from the function around it yet, so pass it as a parameter");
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
      if (!function->isKept && !function->isAsync) {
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
      if (!site.closure->captures.empty() && !site.isAwaited && parameter != nullptr && parameter->keptUses > 0) {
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

  static Type withoutExtras(const Member &found, Type type, Type wanted) {
    if (found.method == nullptr || type.kind != TypeKind::Function || wanted.kind != TypeKind::Function) {
      return type;
    }
    std::vector<Type> parameters = type.signature->parameters;
    while (parameters.size() > wanted.signature->parameters.size() &&
           found.method->parameters[parameters.size() - 1].defaultValue) {
      parameters.pop_back();
    }
    return functionOf(std::move(parameters), type.signature->result);
  }

  bool opensResult(const Member &found, Type type, Type wanted) {
    if (found.method == nullptr || type.kind != TypeKind::Function || wanted.kind != TypeKind::Function ||
        type.signature->parameters != wanted.signature->parameters) {
      return false;
    }
    Type given = type.signature->result;
    Type expected = wanted.signature->result;
    if (given.kind != TypeKind::Object || expected.kind != TypeKind::Object ||
        expected.shape->declaration != nullptr) {
      return false;
    }
    if (!comparing.insert({given.shape, expected.shape}).second) {
      return true;
    }
    bool fits = !conversionProblem(*given.shape, *expected.shape);
    comparing.erase({given.shape, expected.shape});
    return fits;
  }

  void noteConversion(Shape &source, Shape &target, Span span) {
    target.isDynamic = true;
    if (std::find(conversions.begin(), conversions.end(), std::make_pair(&source, &target)) != conversions.end()) {
      return;
    }
    conversions.emplace_back(&source, &target);
    for (const Member &wanted : target.members) {
      const Member *found = findMember(source, wanted.name);
      if (found->method == nullptr) {
        continue;
      }
      noteMethodCall(*found->method, span);
      found->method->isValue = true;
      Type given = *found->method->returnType;
      if (given != wanted.type.signature->result) {
        noteConversion(*given.shape, *wanted.type.signature->result.shape, span);
      }
    }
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
      if (found->method != nullptr && found->method->generic) {
        return "'" + wanted.name + "' has type parameters";
      }
      if (found->kind == MemberKind::Method && wanted.kind == MemberKind::Field) {
        return "'" + wanted.name + "' is a method, not a property";
      }
      Span span;
      if (source.declaration != nullptr) {
        span = source.declaration->span;
      }
      Type type = withoutExtras(*found, typeOfMember(*found, span), wanted.type);
      if (type != wanted.type && !opensResult(*found, type, wanted.type)) {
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
      noteConversion(source, *target.shape, expression->span);
    }
    insertCast(expression, target);
  }

  static void decay(ExpressionPointer &expression) {
    if (std::optional<Type> base = literalBase(expression->type)) {
      insertCast(expression, *base);
      return;
    }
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

  bool fitsAny(const Expression &expression, Type target) {
    if (isPartOf(expression.type, target) || widensUnion(expression.type, target)) {
      return true;
    }
    std::optional<Type> literal = literalOf(expression);
    if (literal && hasAlternative(target, *literal)) {
      return true;
    }
    std::vector<Type> members = alternativesOf(target);
    return std::any_of(members.begin(), members.end(),
                       [&](Type member) { return !isMixed(member) && fitsAlternative(expression, member); });
  }

  bool fitsShape(const Expression &expression, Type target) {
    if (target.kind == TypeKind::Union) {
      std::vector<Type> members = alternativesOf(target);
      return fitsAny(expression, target) ||
             std::any_of(members.begin(), members.end(), [&](Type member) { return fitsShape(expression, member); });
    }
    if (expression.kind == ExpressionKind::Array) {
      const std::vector<ExpressionPointer> &elements = static_cast<const ArrayExpression &>(expression).elements;
      if (isSequence(target)) {
        return std::all_of(elements.begin(), elements.end(), [&](const ExpressionPointer &element) {
          return element->kind != ExpressionKind::Spread && fitsShape(withoutCasts(*element), *target.element);
        });
      }
      bool fits = target.kind == TypeKind::Tuple && elements.size() == target.alternatives->members.size();
      for (size_t index = 0; fits && index < elements.size(); index++) {
        fits = elements[index]->kind != ExpressionKind::Spread &&
               fitsShape(withoutCasts(*elements[index]), target.alternatives->members[index]);
      }
      return fits;
    }
    if (expression.kind != ExpressionKind::Object || target.kind != TypeKind::Object ||
        target.shape->declaration != nullptr) {
      return fitsAny(expression, target);
    }
    const auto &object = static_cast<const ObjectExpression &>(expression);
    for (const Member &wanted : target.shape->members) {
      if (findMember(*expression.type.shape, wanted.name) == nullptr && !wanted.isOptional) {
        return false;
      }
    }
    for (const ObjectEntry &entry : object.entries) {
      if (entry.isSpread) {
        continue;
      }
      const Member *wanted = findMember(*target.shape, entry.name);
      if (wanted == nullptr || !fitsShape(withoutCasts(*entry.value), wanted->type)) {
        return false;
      }
    }
    return true;
  }

  bool canAssert(Type source, Type target) const {
    for (Type wanted : alternativesOf(target)) {
      for (Type member : alternativesOf(source)) {
        if (wanted == member || widenLiteral(wanted) == member || widenLiteral(member) == wanted) {
          return true;
        }
        if (member.kind == TypeKind::Array && wanted.kind == TypeKind::Array && member.isReadonly &&
            *member.element == *wanted.element) {
          return source == member && target == wanted;
        }
        if (member.kind != TypeKind::Object || wanted.kind != TypeKind::Object ||
            wanted.shape->declaration == nullptr) {
          continue;
        }
        if (member.shape->declaration != nullptr &&
            derivesFrom(wanted.shape->declaration, member.shape->declaration)) {
          return true;
        }
      }
    }
    return false;
  }

  bool canOpen(Type source, Type target, Span span) {
    if (source.kind != TypeKind::Object || source.shape->declaration != nullptr || target.kind != TypeKind::Object ||
        target.shape->declaration == nullptr || conversionProblem(*target.shape, *source.shape)) {
      return false;
    }
    source.shape->isDynamic = true;
    for (const Member &wanted : source.shape->members) {
      const Member *found = findMember(*target.shape, wanted.name);
      if (found->method != nullptr) {
        noteMethodCall(*found->method, span);
        found->method->isValue = true;
      }
    }
    return true;
  }

  Type resolveAs(ExpressionPointer &expression) {
    auto &conversion = static_cast<AsExpression &>(*expression);
    ExpressionPointer operand = std::move(conversion.operand);
    if (conversion.isConst) {
      isConstant = true;
      checkExpression(operand);
      isConstant = false;
      std::optional<Type> literal = literalOf(*operand);
      if (operand->kind != ExpressionKind::Array && operand->kind != ExpressionKind::Object && !literal) {
        throw CompileError(conversion.span, "'as const' only works on values written out in place");
      }
      if (literal && operand->type != *literal) {
        insertCast(operand, *literal);
      }
      expression = std::move(operand);
      return expression->type;
    }
    Type target = resolveType(conversion.target);
    if (target == Type::Void) {
      throw CompileError(conversion.span, "a value cannot become 'void'");
    }
    Span span = conversion.span;
    if (conversion.isSatisfies) {
      const Type *expected = nullptr;
      if (operand->kind == ExpressionKind::Function) {
        expected = &target;
      }
      Type type = checkExpression(operand, expected);
      requireElementType(*operand);
      if (!satisfies(type, target) && !fitsShape(*operand, target)) {
        throw CompileError(span, "'" + typeName(type) + "' does not satisfy '" + typeName(target) + "'");
      }
      expression = std::move(operand);
      return type;
    }
    Type source = checkExpression(operand, &target);
    try {
      coerce(operand, target);
    } catch (const CompileError &) {
      if (!canAssert(source, target) && !canOpen(source, target, span)) {
        throw;
      }
      auto cast = std::make_unique<CastExpression>(span, target, std::move(operand));
      cast->isAssertion = true;
      operand = std::move(cast);
    }
    expression = std::move(operand);
    return target;
  }

  bool fitsAlternative(const Expression &expression, Type target) {
    Type source = expression.type;
    if (source.kind == TypeKind::Object && target.kind == TypeKind::Object) {
      return !conversionProblem(*source.shape, *target.shape);
    }
    if (expression.kind == ExpressionKind::Array && isSequence(target) && source.kind != TypeKind::Tuple) {
      return true;
    }
    if (expression.kind == ExpressionKind::Array && target.kind == TypeKind::Tuple) {
      const std::vector<ExpressionPointer> &elements = static_cast<const ArrayExpression &>(expression).elements;
      const std::vector<Type> &wanted = target.alternatives->members;
      bool fits = elements.size() == wanted.size();
      for (size_t index = 0; fits && index < wanted.size(); index++) {
        fits = elements[index]->kind != ExpressionKind::Spread && fitsAny(*elements[index], wanted[index]);
      }
      return fits;
    }
    if (isNumeric(target) && isNumeric(source)) {
      return isAdaptable(expression) || rangeFits(expression, target) || widensTo(source, target);
    }
    return widensTo(source, target);
  }

  static bool isPartOf(Type source, Type target) {
    for (Type member : alternativesOf(source)) {
      bool isBase = member.kind == TypeKind::Literal && hasAlternative(target, member.literal->base);
      if (!hasAlternative(target, member) && !isBase) {
        return false;
      }
    }
    return true;
  }

  static bool widensUnion(Type source, Type target) {
    if (source.kind != TypeKind::Union) {
      return false;
    }
    std::vector<Type> wanted = alternativesOf(target);
    for (Type member : alternativesOf(source)) {
      bool isKnown = isPartOf(member, target);
      for (Type candidate : wanted) {
        isKnown = isKnown || (member.kind == TypeKind::Object && candidate.kind == TypeKind::Object &&
                              member.shape->declaration != nullptr && candidate.shape->declaration != nullptr &&
                              derivesFrom(member.shape->declaration, candidate.shape->declaration));
      }
      if (!isKnown) {
        return false;
      }
    }
    return true;
  }

  bool coerceMixed(ExpressionPointer &expression, Type target) {
    Type source = expression->type;
    if (source == Type::Void || (!isMixed(source) && !isMixed(target))) {
      return false;
    }
    if (isPartOf(source, target) || widensUnion(source, target)) {
      insertCast(expression, target);
      return true;
    }
    std::optional<Type> literal = literalOf(*expression);
    if (literal && hasAlternative(target, *literal)) {
      insertCast(expression, target);
      return true;
    }
    if (literalBase(source) && !isMixed(target)) {
      decay(expression);
      coerce(expression, target);
      return true;
    }
    if (target.kind != TypeKind::Union || isMixed(source)) {
      return false;
    }
    for (Type member : target.alternatives->members) {
      if (!isMixed(member) && fitsAlternative(*expression, member)) {
        coerce(expression, member);
        insertCast(expression, target);
        return true;
      }
    }
    return false;
  }

  void coerceTuple(ArrayExpression &array, Type target) {
    const std::vector<Type> &wanted = target.alternatives->members;
    if (array.elements.size() != wanted.size()) {
      throw CompileError(array.span, "'" + typeName(target) + "' needs exactly " + std::to_string(wanted.size()) +
                                         " values but got " + std::to_string(array.elements.size()));
    }
    for (size_t index = 0; index < wanted.size(); index++) {
      if (array.elements[index]->kind == ExpressionKind::Spread) {
        throw CompileError(array.elements[index]->span, "a tuple needs its values listed one by one");
      }
      coerce(array.elements[index], wanted[index]);
    }
    array.type = target;
  }

  void coerce(ExpressionPointer &expression, Type target) {
    Type source = expression->type;
    if (source == target || coerceMixed(expression, target)) {
      return;
    }
    if (expression->kind == ExpressionKind::Array && target.kind == TypeKind::Tuple) {
      coerceTuple(static_cast<ArrayExpression &>(*expression), target);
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
    if ((isMixed(left->type) || isMixed(right->type)) && left->type != Type::Void && right->type != Type::Void) {
      requireElementType(*left);
      requireElementType(*right);
      Type type = unionOf({left->type, right->type});
      coerce(left, type);
      coerce(right, type);
      return type;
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
    std::vector<Type> given;
    bool hasMixed = false;
    for (const ReturnStatement *statement : returns) {
      if (statement->value && statement->value->type != Type::Void && !isEmptyArray(statement->value->type)) {
        given.push_back(statement->value->type);
        hasMixed = hasMixed || isMixed(statement->value->type);
      }
    }
    if (hasMixed) {
      return unionOf(given);
    }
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
    Type remaining = type;
    if (!isText(type) && !literalBase(type) && type.kind != TypeKind::Enum) {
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
        if (std::optional<Type> literal = literalOf(*clause.test)) {
          narrowEqual(flow, *statement.value, *literal, true);
          narrowEqual(start, *statement.value, *literal, false);
          remaining = without(remaining, *literal);
        }
      } else {
        hasDefault = true;
      }
      flow = merge(flow, previous);
      checkBlock(*clause.body);
    }
    if (type.kind == TypeKind::Enum && !hasDefault) {
      hasDefault = true;
      for (const EnumMember &member : enumerations.at(type.enumeration)->members) {
        std::string value = member.text;
        if (!type.enumeration->isText) {
          value = std::to_string(member.number);
        }
        hasDefault = hasDefault && covered.contains(value);
      }
    }
    hasDefault = hasDefault || remaining == Type::Never;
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

  void checkDeferred(Statement &body) {
    std::vector<JumpTarget> outerJumps = std::exchange(jumps, {});
    Flow start = flow;
    bool wasInsideDefer = std::exchange(insideDefer, true);
    bool wasProtected = std::exchange(isProtected, false);
    checkStatement(body);
    jumps = std::move(outerJumps);
    flow = start;
    insideDefer = wasInsideDefer;
    isProtected = wasProtected;
  }

  void checkThrow(ThrowStatement &statement) {
    checkExpression(statement.value);
    Type type = statement.value->type;
    for (Type member : alternativesOf(type)) {
      if (!isError(member)) {
        throw CompileError(statement.value->span, "only Error and classes that extend it can be thrown, not '" +
                                                      typeName(type) + "'");
      }
    }
    if (statement.value->kind == ExpressionKind::Identifier) {
      const Variable *variable = static_cast<const IdentifierExpression &>(*statement.value).variable;
      if (variable != nullptr && variable->isUsing && !variable->isCaught) {
        throw CompileError(statement.value->span,
                           "'" + variable->name + "' is freed when this block ends, so it cannot be thrown");
      }
    }
    coerce(statement.value, errorType());
    if (!isProtected) {
      if (insideDefer) {
        throw CompileError(statement.span, "an error cannot leave this block, so catch it here");
      }
      if (currentFunction != nullptr) {
        currentFunction->throws = true;
      }
    }
    flow = unreachable;
  }

  void checkTry(TryStatement &statement) {
    forget(statement.assigned);
    if (statement.finalizer) {
      checkDeferred(*statement.finalizer);
    }
    if (!statement.handler) {
      checkBlock(*statement.body);
      forget(statement.assigned);
      return;
    }
    if (statement.annotation) {
      const std::string &name = statement.annotation->name;
      if (name != "unknown" && name != "any" && resolveType(*statement.annotation) != errorType()) {
        throw CompileError(statement.nameSpan, "a caught error has type 'Error', so check it with instanceof");
      }
    }
    Flow start = flow;
    bool wasProtected = std::exchange(isProtected, true);
    checkBlock(*statement.body);
    isProtected = wasProtected;
    Flow completed = std::exchange(flow, start);
    Scope handlerScope;
    handlerScope.parent = scope;
    scope = &handlerScope;
    statement.variable = createVariable(statement.name, errorType(), true);
    statement.variable->isUsing = true;
    statement.variable->isCaught = true;
    statement.variable->span = statement.nameSpan;
    statement.variable->isDeclared = statement.name[0] != '%';
    noteVariable(statement.nameSpan, *statement.variable);
    declare(statement.nameSpan, statement.name).variable = statement.variable;
    checkBlock(*statement.handler);
    scope = handlerScope.parent;
    flow = merge(flow, completed);
    if (statement.finalizer) {
      forget(statement.assigned);
    }
  }

  static void markUnused(Expression &expression) {
    if (expression.kind == ExpressionKind::Yield) {
      static_cast<YieldExpression &>(expression).isUsed = false;
    }
  }

  void checkStatement(Statement &statement) {
    if (!recovers(statement.span)) {
      visitStatement(statement);
      return;
    }
    Flow start = flow;
    if (attempt([&]() { visitStatement(statement); })) {
      return;
    }
    flow = std::move(start);
    flow.unassigned.clear();
    if (statement.kind == StatementKind::Return || statement.kind == StatementKind::Throw) {
      flow = unreachable;
    }
    if (statement.kind != StatementKind::Variable) {
      return;
    }
    for (const Declarator &declarator : static_cast<const VariableStatement &>(statement).declarators) {
      auto entry = scope->symbols.find(declarator.name);
      if (entry != scope->symbols.end() && entry->second.function == nullptr &&
          (entry->second.variable == nullptr || entry->second.variable->type == Type::Void)) {
        entry->second.isBroken = true;
      }
    }
  }

  void visitStatement(Statement &statement) {
    switch (statement.kind) {
    case StatementKind::Empty:
    case StatementKind::Function:
      return;
    case StatementKind::Expression:
      checkExpressionStatement(static_cast<ExpressionStatement &>(statement).expression);
      return;
    case StatementKind::Throw:
      checkThrow(static_cast<ThrowStatement &>(statement));
      return;
    case StatementKind::Try:
      checkTry(static_cast<TryStatement &>(statement));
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
      if (scope->parent != nullptr) {
        throw CompileError(statement.span, "classes, enums and types inside functions or blocks are not supported yet");
      }
      if (statement.kind == StatementKind::Class && !static_cast<ClassStatement &>(statement).generic) {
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
      narrow(flow, *branch.condition, true);
      narrow(start, *branch.condition, false);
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
      forget(loop.assigned);
      enterJump(true);
      Flow exit;
      if (statement.kind == StatementKind::While) {
        checkCondition(loop.condition);
        exit = flow;
        narrow(exit, *loop.condition, false);
        narrow(flow, *loop.condition, true);
        checkStatement(*loop.body);
      } else {
        checkStatement(*loop.body);
        flow = merge(flow, jumps.back().continueFlow);
        checkCondition(loop.condition);
        exit = flow;
        narrow(exit, *loop.condition, false);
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
    case StatementKind::Defer:
      checkDeferred(*static_cast<DeferStatement &>(statement).body);
      return;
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
          if (currentFunction->isAsync) {
            expected = &currentFunction->resultType;
          }
        }
        checkExpression(result.value, expected);
        if (currentFunction->isAsync && isPromise(result.value->type)) {
          auto await = std::make_unique<AwaitExpression>(result.value->span, std::move(result.value));
          await->type = await->operand->type.shape->arguments[0];
          noteValueCall(await->span);
          result.value = std::move(await);
        }
        checkReturnedMemory(*result.value);
      }
      currentReturns->push_back(&result);
      currentFunction->returned.push_back(&result);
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
    if (type.kind == TypeKind::Union) {
      bool isOwned = true;
      for (Type member : type.alternatives->members) {
        isOwned = isOwned && (isNullish(member) || member == Type::String || member == Type::Allocator ||
                              member.kind == TypeKind::Pointer ||
                              member.kind == TypeKind::Array || member.kind == TypeKind::Object ||
                              member.kind == TypeKind::Function);
      }
      if (isOwned) {
        return;
      }
    }
    if (type != Type::String && type != Type::Allocator && type.kind != TypeKind::Array &&
        type.kind != TypeKind::Object && type.kind != TypeKind::Function && type.kind != TypeKind::Pointer) {
      throw CompileError(expression.span, "only strings, arrays, objects, functions and arenas can be freed, not '" +
                                              typeName(type) + "'");
    }
  }

  static bool isIterable(Type type) {
    if (type.kind != TypeKind::Object) {
      return false;
    }
    const Member *found = findMember(*type.shape, iteratorName);
    return found != nullptr && found->kind == MemberKind::Method;
  }

  Type iteratorOf(Type type, Span span) {
    requireComplete(type, span);
    Type iterator = typeOfMember(*findMember(*type.shape, iteratorName), span).signature->result;
    const Member *next = nullptr;
    if (iterator.kind == TypeKind::Object) {
      requireComplete(iterator, span);
      next = findMember(*iterator.shape, "next");
    }
    if (next == nullptr || next->kind != MemberKind::Method || !typeOfMember(*next, span).signature->result.isStep) {
      throw CompileError(span, "the iterator of '" + typeName(type) +
                                   "' needs a method next() that returns an IteratorResult");
    }
    return iterator;
  }

  Type iterationType(Type type, Span span) {
    Type iterator = iteratorOf(type, span);
    Type step = typeOfMember(*findMember(*iterator.shape, "next"), span).signature->result;
    return step.element->alternatives->members[0];
  }

  ExpressionPointer callMember(const std::string &object, const std::string &method, Span span) {
    auto callee = std::make_unique<MemberExpression>(span, std::make_unique<IdentifierExpression>(span, object), method);
    return std::make_unique<CallExpression>(span, std::move(callee), std::vector<ExpressionPointer>());
  }

  Type prepareIteration(ForOfStatement &loop, Type type) {
    Span span = loop.iterable->span;
    Type element = iterationType(type, span);
    loop.source = createVariable("%iterable", type, true);
    scope->symbols["%iterable"].variable = loop.source;
    loop.start = callMember("%iterable", iteratorName, span);
    loop.iterator = createVariable("%iterator", checkExpression(loop.start), true);
    scope->symbols["%iterator"].variable = loop.iterator;
    loop.step = callMember("%iterator", "next", span);
    checkExpression(loop.step);
    return element;
  }

  ExpressionPointer collectValues(ExpressionPointer source, Type type) {
    Span span = source->span;
    std::string name = "collectValues";
    if (isFresh(*source)) {
      name = "consumeValues";
    }
    FunctionStatement &function = instantiateFunction(*units[program.prelude]->root.symbols.at(name).function,
                                                      {type, iterationType(type, span)}, span);
    checkedArguments.insert(source.get());
    std::vector<ExpressionPointer> arguments;
    arguments.push_back(std::move(source));
    auto call = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, name),
                                                 std::move(arguments));
    call->isFresh = true;
    call->type = resolveFunctionCall(*call, function);
    return call;
  }

  void checkForOf(ForOfStatement &loop) {
    Scope loopScope;
    loopScope.parent = scope;
    scope = &loopScope;
    declare(loop.nameSpan, loop.name);
    Type type = checkExpression(loop.iterable);
    if (type.kind == TypeKind::Tuple && !type.isStep) {
      openTuple(loop.iterable);
      type = loop.iterable->type;
    }
    requireElementType(*loop.iterable);
    Type element = Type::String;
    if (isSequence(type)) {
      element = *type.element;
    } else if (isIterable(type)) {
      element = prepareIteration(loop, type);
    } else if (type != Type::String) {
      throw CompileError(loop.iterable->span, "'for...of' needs an array, a string or something with [Symbol.iterator], not '" +
                                                  typeName(type) + "'");
    }
    loop.variable = createVariable(loop.name, element, loop.isConst);
    loop.variable->span = loop.nameSpan;
    loop.variable->isDeclared = loop.name[0] != '%';
    noteVariable(loop.nameSpan, *loop.variable);
    if (isSequence(type)) {
      noteRead(*loop.iterable);
    }
    loopScope.symbols[loop.name].variable = loop.variable;
    forget(loop.assigned);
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
      if (!declarator.initializer && annotation && hoisted == nullptr && hasAlternative(*annotation, Type::Undefined)) {
        declarator.initializer = std::make_unique<IdentifierExpression>(declarator.span, "undefined");
      }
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
      variable->span = declarator.span;
      variable->isDeclared = declarator.name[0] != '%' && declarator.name != "default";
      variable->isLocal = variable->isDeclared && scope->parent != nullptr;
      variable->isOwner = variable->isDeclared && declarator.initializer && ownsMemory(*declarator.initializer);
      noteVariable(declarator.span, *variable);
      if (!declarator.initializer) {
        flow.unassigned.insert(variable);
      }
      if (statement.isConst) {
        variable->constant = declarator.initializer->constant;
        if (declarator.initializer->kind == ExpressionKind::Function) {
          variable->function = static_cast<const FunctionExpression &>(*declarator.initializer).function.get();
        }
      }
      if (scope->parent == nullptr) {
        variable->isGlobal = true;
        variable->globalIndex = declaredGlobals;
        declaredGlobals++;
      }
      declarator.variable = variable;
      scope->symbols[declarator.name].variable = variable;
      if (declarator.initializer) {
        narrowAssigned({variable, ""}, type, *declarator.initializer);
      }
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
      if (isNullish(type) || type == Type::Never) {
        throw CompileError(declarator.span, "'" + declarator.name + "' needs a type, such as string | null");
      }
    }
    if (type == Type::Void) {
      throw CompileError(declarator.span, "a variable cannot have type 'void'");
    }
    coerce(declarator.initializer, type);
    if (statement.isUsing) {
      if (isPromise(declarator.initializer->type) && !program.isLibrary(declarator.span.file)) {
        throw CompileError(declarator.span, "'await' frees a promise, so use 'const' instead of 'using'");
      }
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
    noteVariable(declarator.span, variable);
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
    forget(loop.assigned);
    enterJump(true);
    if (loop.condition) {
      checkCondition(loop.condition);
      if (!isAlwaysTrue(*loop.condition)) {
        exit = flow;
        narrow(exit, *loop.condition, false);
      }
      narrow(flow, *loop.condition, true);
    }
    checkStatement(*loop.body);
    flow = merge(flow, jumps.back().continueFlow);
    if (loop.update) {
      checkExpression(loop.update);
    }
    flow = merge(exit, leaveJump().breakFlow);
    scope = loopScope.parent;
  }

  void checkCondition(ExpressionPointer &condition, const Type *expected = nullptr) {
    if (checkExpression(condition, expected) == Type::Void) {
      throw CompileError(condition->span, "a void value cannot be used as a condition");
    }
  }

  Type checkExpression(ExpressionPointer &expression, const Type *expected = nullptr) {
    bool allowsPartial = std::exchange(allowsPartialThis, false);
    bool takesStruct = std::exchange(allowsStructValue, false);
    bool wasConstant = isConstant;
    bool isWritten = expression->kind == ExpressionKind::Array || expression->kind == ExpressionKind::Object;
    isConstant = isConstant && isWritten;
    if (allowsPartial && isThis(*expression)) {
      allowsPartialThis = true;
    }
    Type type = resolve(expression, expected);
    allowsPartialThis = false;
    isConstant = wasConstant;
    expression->type = type;
    if (isStruct(type) && !takesStruct) {
      throw CompileError(expression->span, "a C struct cannot be used as a value, use its fields or its pointer");
    }
    if (wasConstant && !isWritten) {
      if (std::optional<Type> literal = literalOf(*expression)) {
        expression->type = *literal;
      }
    }
    return expression->type;
  }

  static std::optional<Path> pathOf(const Expression &expression) {
    const Expression &plain = withoutCasts(expression);
    if (plain.kind == ExpressionKind::Identifier) {
      const Variable *variable = static_cast<const IdentifierExpression &>(plain).variable;
      if (variable == nullptr) {
        return std::nullopt;
      }
      return Path{variable, ""};
    }
    if (plain.kind == ExpressionKind::Assign) {
      return pathOf(*static_cast<const AssignExpression &>(plain).target);
    }
    if (plain.kind != ExpressionKind::Member) {
      return std::nullopt;
    }
    const auto &member = static_cast<const MemberExpression &>(plain);
    if (member.getter != nullptr || member.object->type.kind == TypeKind::String || isSequence(member.object->type)) {
      return std::nullopt;
    }
    std::optional<Path> path = pathOf(*member.object);
    if (path) {
      path->second += "." + member.property;
    }
    return path;
  }

  static Type without(Type type, Type removed) {
    std::vector<Type> kept;
    for (Type member : alternativesOf(type)) {
      if (member == Type::Boolean && removed.kind == TypeKind::Literal && removed.literal->base == Type::Boolean) {
        kept.push_back(booleanLiteral(!removed.literal->isTrue));
      } else if (member != removed) {
        kept.push_back(member);
      }
    }
    return unionOf(kept);
  }

  template <typename Keep> static void narrowWith(Flow &target, const Expression &expression, Keep keep) {
    std::optional<Path> path = pathOf(expression);
    if (!path) {
      return;
    }
    Type current = withoutCasts(expression).type;
    auto known = target.narrowed.find(*path);
    if (known != target.narrowed.end()) {
      current = known->second;
    }
    std::vector<Type> kept;
    for (Type member : alternativesOf(current)) {
      Type result = keep(member);
      if (result != Type::Never) {
        kept.push_back(result);
      }
    }
    Type type = unionOf(kept);
    if (type == Type::Never) {
      target.isReachable = target.isReachable && current == Type::Never;
    }
    if (type != current && type != Type::Never) {
      target.narrowed[*path] = type;
    }
  }

  static bool canEqual(Type member, Type literal) {
    if (member == literal) {
      return true;
    }
    return literal.kind == TypeKind::Literal && (member == literal.literal->base ||
                                                 (isNumeric(member) && literal.literal->base == Type::Number));
  }

  static void narrowChain(Flow &target, const Expression &expression) {
    const Expression &plain = withoutCasts(expression);
    if (plain.kind == ExpressionKind::Chain) {
      narrowChain(target, *static_cast<const ChainExpression &>(plain).operand);
    } else if (plain.kind == ExpressionKind::Member) {
      narrowChain(target, *static_cast<const MemberExpression &>(plain).object);
    } else if (plain.kind == ExpressionKind::Index) {
      narrowChain(target, *static_cast<const IndexExpression &>(plain).object);
    } else if (plain.kind == ExpressionKind::Call) {
      const auto &call = static_cast<const CallExpression &>(plain);
      if (call.callee->kind == ExpressionKind::Member && call.callKind == CallKind::Builtin) {
        narrowChain(target, *call.arguments[0]);
      } else {
        narrowChain(target, *call.callee);
      }
    } else if (plain.kind == ExpressionKind::NonNull) {
      const auto &guard = static_cast<const NonNullExpression &>(plain);
      if (guard.isGuard) {
        narrowWith(target, *guard.operand, [](Type member) { return withoutNullish(member); });
        narrowChain(target, *guard.operand);
      }
    }
  }

  static void narrowStep(Flow &target, const Expression &value, bool isDone) {
    const Expression &plain = withoutCasts(value);
    if (plain.kind != ExpressionKind::Member) {
      return;
    }
    const auto &member = static_cast<const MemberExpression &>(plain);
    if (!member.object->type.isStep || member.property != "done") {
      return;
    }
    std::optional<Path> path = pathOf(*member.object);
    if (!path) {
      return;
    }
    size_t position = 0;
    if (isDone) {
      position = 1;
    }
    path->second += ".value";
    target.narrowed[*path] = member.object->type.element->alternatives->members[position];
  }

  static void narrowEqual(Flow &target, const Expression &value, Type literal, bool isEqual) {
    if (literal.kind == TypeKind::Literal && literal.literal->base == Type::Boolean) {
      narrowStep(target, value, literal.literal->isTrue == isEqual);
    }
    if (isEqual != (literal == Type::Undefined)) {
      narrowChain(target, value);
    }
    narrowWith(target, value, [&](Type member) {
      if (!isEqual) {
        return without(member, literal);
      }
      if (!canEqual(member, literal)) {
        return Type::Never;
      }
      if (member == Type::Boolean) {
        return literal;
      }
      return member;
    });
    const Expression &plain = withoutCasts(value);
    if (plain.kind != ExpressionKind::Member) {
      return;
    }
    const auto &member = static_cast<const MemberExpression &>(plain);
    if (member.object->type.kind != TypeKind::Union) {
      return;
    }
    narrowWith(target, *member.object, [&](Type owner) {
      if (owner.kind != TypeKind::Object) {
        return owner;
      }
      const Member *found = findMember(*owner.shape, member.property);
      if (found == nullptr || found->kind != MemberKind::Field) {
        return owner;
      }
      if (!isEqual) {
        if (found->type == literal) {
          return Type::Never;
        }
        return owner;
      }
      for (Type alternative : alternativesOf(found->type)) {
        if (canEqual(alternative, literal)) {
          return owner;
        }
      }
      return Type::Never;
    });
  }

  static bool canBeFalse(Type type) {
    if (type.kind == TypeKind::Literal) {
      return type == textLiteral("") || type == numberLiteral(0) || type == booleanLiteral(false);
    }
    return isText(type) || type.kind == TypeKind::Enum || isNullish(type);
  }

  static void narrowTruth(Flow &target, const Expression &value, bool isTrue) {
    narrowStep(target, value, isTrue);
    if (isTrue) {
      narrowChain(target, value);
    }
    narrowWith(target, value, [&](Type member) {
      if (member == Type::Boolean) {
        return booleanLiteral(isTrue);
      }
      bool isPossible = canBeFalse(member);
      if (isTrue) {
        isPossible = !isNullish(member) && !(member.kind == TypeKind::Literal && canBeFalse(member));
      }
      if (isPossible) {
        return member;
      }
      return Type::Never;
    });
    const Expression &plain = withoutCasts(value);
    if (plain.kind != ExpressionKind::Member) {
      return;
    }
    const auto &member = static_cast<const MemberExpression &>(plain);
    if (member.object->type.kind != TypeKind::Union) {
      return;
    }
    narrowWith(target, *member.object, [&](Type owner) {
      if (owner.kind != TypeKind::Object) {
        return owner;
      }
      const Member *found = findMember(*owner.shape, member.property);
      if (found == nullptr || found->kind != MemberKind::Field) {
        return owner;
      }
      for (Type alternative : alternativesOf(found->type)) {
        bool isAlwaysFalse = isNullish(alternative) || (alternative.kind == TypeKind::Literal && canBeFalse(alternative));
        if ((isTrue && !isAlwaysFalse) || (!isTrue && canBeFalse(alternative))) {
          return owner;
        }
      }
      return Type::Never;
    });
  }

  static void narrowTest(Flow &target, const TestExpression &test, bool isTrue) {
    if (test.kind == ExpressionKind::In) {
      narrowWith(target, *test.right, [&](Type member) {
        if ((findMember(*member.shape, test.property) != nullptr) == isTrue) {
          return member;
        }
        return Type::Never;
      });
      return;
    }
    narrowWith(target, *test.left, [&](Type member) {
      if (test.wanted != Type::Void) {
        if (hasAlternative(test.wanted, member) == isTrue) {
          return member;
        }
        return Type::Never;
      }
      if (test.wantsArray) {
        if (isSequence(member) == isTrue) {
          return member;
        }
        return Type::Never;
      }
      const ClassStatement *declaration = nullptr;
      if (member.kind == TypeKind::Object) {
        declaration = member.shape->declaration;
      }
      if (derivesFrom(declaration, test.declaration)) {
        if (isTrue) {
          return member;
        }
        return Type::Never;
      }
      if (!isTrue) {
        return member;
      }
      if (declaration != nullptr && derivesFrom(test.declaration, declaration)) {
        return objectOf(test.declaration->shape);
      }
      return Type::Never;
    });
  }

  static void narrow(Flow &target, const Expression &condition, bool isTrue) {
    if (condition.kind == ExpressionKind::Cast) {
      const Expression &plain = withoutCasts(condition);
      if (plain.kind == ExpressionKind::Identifier || plain.kind == ExpressionKind::Member) {
        narrowTruth(target, condition, isTrue);
      }
      return;
    }
    if (condition.kind == ExpressionKind::Unary) {
      const auto &unary = static_cast<const UnaryExpression &>(condition);
      if (unary.operation == UnaryOperator::Not) {
        narrow(target, *unary.operand, !isTrue);
      }
      return;
    }
    if (condition.kind == ExpressionKind::Logical) {
      const auto &logical = static_cast<const LogicalExpression &>(condition);
      if (logical.operation == LogicalOperator::Coalesce) {
        return;
      }
      bool needsBoth = (logical.operation == LogicalOperator::And) == isTrue;
      if (needsBoth) {
        narrow(target, *logical.left, isTrue);
        narrow(target, *logical.right, isTrue);
        return;
      }
      Flow skipped = target;
      narrow(skipped, *logical.left, isTrue);
      narrow(target, *logical.left, !isTrue);
      narrow(target, *logical.right, isTrue);
      target = merge(skipped, target);
      return;
    }
    if (condition.kind == ExpressionKind::InstanceOf || condition.kind == ExpressionKind::In) {
      narrowTest(target, static_cast<const TestExpression &>(condition), isTrue);
      return;
    }
    if (condition.kind != ExpressionKind::Binary) {
      narrowTruth(target, condition, isTrue);
      return;
    }
    const auto &binary = static_cast<const BinaryExpression &>(condition);
    if (binary.operation != BinaryOperator::Equal && binary.operation != BinaryOperator::NotEqual) {
      return;
    }
    bool isEqual = (binary.operation == BinaryOperator::Equal) == isTrue;
    const Expression *value = binary.left.get();
    const Expression *other = binary.right.get();
    if (literalOf(*value)) {
      std::swap(value, other);
    }
    std::optional<Type> literal = literalOf(*other);
    if (!literal) {
      return;
    }
    const Expression &plain = withoutCasts(*value);
    if (plain.kind == ExpressionKind::TypeOf) {
      const Expression &tested = *static_cast<const TypeOfExpression &>(plain).operand;
      narrowWith(target, tested, [&](Type member) {
        if ((*literal == textLiteral(typeOfName(member))) == isEqual) {
          return member;
        }
        return Type::Never;
      });
      return;
    }
    if (binary.isLoose && isNullish(*literal)) {
      narrowWith(target, *value, [&](Type member) {
        if (isNullish(member) == isEqual) {
          return member;
        }
        return Type::Never;
      });
      return;
    }
    narrowEqual(target, *value, *literal, isEqual);
  }

  void forget(const std::set<std::string> &assigned) {
    std::erase_if(flow.narrowed, [&](const auto &entry) {
      const auto &[variable, path] = entry.first;
      if (assigned.contains(variable->name)) {
        return true;
      }
      for (const std::string &name : assigned) {
        if (name[0] == '.' && (path + ".").find(name + ".") != std::string::npos) {
          return true;
        }
      }
      return false;
    });
  }

  void narrowAssigned(const Path &path, Type declared, const Expression &value) {
    if (path.second.empty()) {
      std::erase_if(flow.narrowed, [&](const auto &entry) { return entry.first.first == path.first; });
    } else {
      forget({path.second.substr(path.second.rfind('.'))});
    }
    if (declared.kind != TypeKind::Union || literalBase(declared) || value.kind != ExpressionKind::Cast) {
      return;
    }
    Type given = static_cast<const CastExpression &>(value).operand->type;
    if (given != Type::Never && isPartOf(given, declared)) {
      flow.narrowed[path] = given;
    }
  }

  Type useNarrowed(ExpressionPointer &expression, Type declared) {
    expression->type = declared;
    std::optional<Path> path = pathOf(*expression);
    if (!path) {
      return declared;
    }
    auto known = flow.narrowed.find(*path);
    if (known == flow.narrowed.end() || known->second == declared) {
      return declared;
    }
    Type narrowed = known->second;
    insertCast(expression, narrowed);
    return narrowed;
  }

  static void requirePresent(Type type, const MemberExpression &member) {
    for (Type alternative : alternativesOf(type)) {
      if (isNullish(alternative)) {
        throw CompileError(member.span, "this can be '" + typeName(alternative) + "', check it before using '" +
                                            member.property + "'");
      }
    }
  }

  Type resolveUnionProperty(const MemberExpression &member, Type type) {
    std::vector<Type> results;
    requirePresent(type, member);
    for (Type alternative : alternativesOf(type)) {
      alternative = widenLiteral(alternative);
      bool hasLength = alternative == Type::String || alternative.kind == TypeKind::Tuple || isSequence(alternative);
      if (hasLength && member.property == "length") {
        results.push_back(Type::Number);
        continue;
      }
      if (alternative.kind != TypeKind::Object) {
        throw CompileError(member.span, "narrow '" + typeName(type) + "' to one type before using '" + member.property +
                                            "'");
      }
      const Member &found = requireMember(member, alternative);
      if (found.kind != MemberKind::Field) {
        throw CompileError(member.span, "'" + member.property + "' on '" + typeName(type) +
                                            "' is not supported yet, narrow the value to one type first");
      }
      results.push_back(found.type);
    }
    return unionOf(results);
  }

  static bool isComparedByValue(Type type) {
    for (Type member : alternativesOf(type)) {
      if (member.kind == TypeKind::Slice || member.kind == TypeKind::Function || member.kind == TypeKind::FixedArray ||
          member.kind == TypeKind::Tuple) {
        return false;
      }
    }
    return true;
  }

  Type resolveMixedEquality(BinaryExpression &binary) {
    Type left = binary.left->type;
    Type right = binary.right->type;
    if (left == Type::Void || right == Type::Void) {
      throw CompileError(binary.span, "void values cannot be compared");
    }
    if (isNullish(left) || isNullish(right)) {
      return Type::Boolean;
    }
    std::optional<Type> literal = literalOf(*binary.left);
    ExpressionPointer *value = &binary.right;
    if (!literal) {
      literal = literalOf(*binary.right);
      value = &binary.left;
    }
    if (literal) {
      bool isPossible = false;
      for (Type member : alternativesOf((*value)->type)) {
        isPossible = isPossible || canEqual(member, *literal);
      }
      if (!isPossible) {
        throw CompileError(binary.span, "'" + typeName((*value)->type) + "' can never be '" + typeName(*literal) + "'");
      }
    }
    std::optional<Type> leftBase = literalBase(left);
    std::optional<Type> rightBase = literalBase(right);
    if ((leftBase || !isMixed(left)) && (rightBase || !isMixed(right))) {
      decay(binary.left);
      decay(binary.right);
      unify(binary.left, binary.right, binary.span);
      return Type::Boolean;
    }
    Type type = unionOf({widenLiteral(left), widenLiteral(right)});
    if (literal && (*value)->type.kind == TypeKind::Union) {
      type = widenLiteral((*value)->type);
    }
    if (!isComparedByValue(type)) {
      throw CompileError(binary.span, "'" + typeName(type) + "' values cannot be compared yet");
    }
    coerce(binary.left, type);
    coerce(binary.right, type);
    return Type::Boolean;
  }

  static void guardOptional(ExpressionPointer &expression, bool isOptional) {
    if (!isOptional || !hasNullish(expression->type)) {
      return;
    }
    Type type = withoutNullish(expression->type);
    if (type == Type::Never) {
      throw CompileError(expression->span, "this is always '" + typeName(expression->type) + "'");
    }
    Span span = expression->span;
    auto guard = std::make_unique<NonNullExpression>(span, std::move(expression));
    guard->isGuard = true;
    guard->type = type;
    expression = std::move(guard);
  }

  Type joinTypes(Type kept, ExpressionPointer &right) {
    if (kept == Type::Never) {
      return right->type;
    }
    if (isPartOf(right->type, kept)) {
      return kept;
    }
    for (Type member : alternativesOf(kept)) {
      if (!isMixed(right->type) && !isMixed(member) && fitsAlternative(*right, member)) {
        return kept;
      }
    }
    return unionOf({kept, right->type});
  }

  Type resolveLogical(LogicalExpression &logical, const Type *expected) {
    checkCondition(logical.left);
    Type left = logical.left->type;
    Flow start = flow;
    if (logical.operation == LogicalOperator::Coalesce) {
      Type kept = withoutNullish(left);
      if (expected == nullptr && kept != Type::Never) {
        expected = &kept;
      }
      checkCondition(logical.right, expected);
      flow = start;
      Type type = joinTypes(kept, logical.right);
      coerce(logical.right, type);
      requireElementType(*logical.right);
      return type;
    }
    bool isAnd = logical.operation == LogicalOperator::And;
    narrow(flow, *logical.left, isAnd);
    checkCondition(logical.right);
    flow = start;
    if (!isMixed(left) || literalBase(left)) {
      return unify(logical.left, logical.right, logical.span);
    }
    std::vector<Type> members;
    for (Type member : alternativesOf(left)) {
      if ((isAnd && canBeFalse(member)) || (!isAnd && !isNullish(member))) {
        members.push_back(member);
      }
    }
    Type type = joinTypes(unionOf(members), logical.right);
    coerce(logical.right, type);
    return type;
  }

  Type resolveChain(ChainExpression &chain) {
    Type type = checkExpression(chain.operand);
    if (type == Type::Void) {
      return type;
    }
    type = unionOf({type, Type::Undefined});
    if (type.kind == TypeKind::FixedArray) {
      throw CompileError(chain.span, "'?.' cannot give a FixedArray yet");
    }
    return type;
  }

  Type resolveTest(ExpressionPointer &expression) {
    auto &test = static_cast<TestExpression &>(*expression);
    if (test.kind == ExpressionKind::In) {
      if (holdsRecord(*test.right)) {
        checkExpression(test.right);
        if (isUserRecord(*test.right)) {
          ExpressionPointer record = std::move(test.right);
          ExpressionPointer key = std::move(test.left);
          Type held = *recordValue(record->type);
          return replaceWithRecordCall(expression, "hasEntry", held, std::move(record), std::move(key));
        }
        checkedArguments.insert(test.right.get());
      }
      if (test.left->kind != ExpressionKind::String) {
        throw CompileError(test.left->span, "'in' needs a property name written as a string");
      }
      checkExpression(test.left);
      test.property = static_cast<const StringExpression &>(*test.left).value;
      for (Type member : alternativesOf(checkExpression(test.right))) {
        if (member.kind != TypeKind::Object) {
          throw CompileError(test.right->span, "'in' needs an object, not '" + typeName(member) + "'");
        }
      }
      return Type::Boolean;
    }
    Type type = checkExpression(test.left);
    if (program.isLibrary(test.span.file) && bindings && test.right->kind == ExpressionKind::Identifier) {
      auto bound = bindings->find(static_cast<const IdentifierExpression &>(*test.right).name);
      if (bound != bindings->end()) {
        test.wanted = bound->second;
        return Type::Boolean;
      }
    }
    openNamespace(test.right);
    const Symbol *symbol = symbolOf(*test.right);
    if (symbol == nullptr || symbol->declaration == nullptr) {
      throw CompileError(test.right->span, "'instanceof' needs a class name on the right");
    }
    test.declaration = symbol->declaration;
    if (test.declaration->generic) {
      throw CompileError(test.right->span, "'instanceof' does not work on a class with type parameters yet");
    }
    bool isPossible = false;
    for (Type member : alternativesOf(type)) {
      if (member.kind != TypeKind::Object) {
        continue;
      }
      const ClassStatement *declaration = member.shape->declaration;
      if (declaration == nullptr) {
        throw CompileError(test.left->span, "'instanceof' does not work on '" + typeName(member) +
                                                "' yet, because it is not a class");
      }
      isPossible = isPossible || derivesFrom(declaration, test.declaration) || derivesFrom(test.declaration, declaration);
    }
    if (!isPossible) {
      throw CompileError(test.span, "'" + typeName(type) + "' can never be a '" + test.declaration->name + "'");
    }
    return Type::Boolean;
  }

  std::optional<Type> narrowedTarget(const Expression &target, Type declared) const {
    if (!isMixed(declared)) {
      return std::nullopt;
    }
    std::optional<Path> path = pathOf(target);
    if (!path) {
      return std::nullopt;
    }
    auto known = flow.narrowed.find(*path);
    if (known == flow.narrowed.end() || isMixed(known->second)) {
      return std::nullopt;
    }
    return known->second;
  }

  Type resolveLogicalAssign(AssignExpression &assign) {
    Type type = resolveTarget(assign.target, true);
    assign.target->type = type;
    Flow start = flow;
    if (assign.logical != LogicalOperator::Coalesce) {
      narrowTruth(flow, *assign.target, assign.logical == LogicalOperator::And);
    }
    checkExpression(assign.value, &type);
    bool isMissing = hasNullish(assign.value->type);
    coerce(assign.value, type);
    flow = start;
    std::optional<Path> path = pathOf(*assign.target);
    if (path) {
      narrowAssigned(*path, Type::Void, *assign.value);
      if (assign.logical != LogicalOperator::And && !isMissing && hasNullish(type)) {
        flow.narrowed[*path] = withoutNullish(type);
      }
    }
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
    case ExpressionKind::Identifier: {
      auto &identifier = static_cast<IdentifierExpression &>(*expression);
      if (identifier.name == "undefined" && lookup("undefined") == nullptr) {
        expression = std::make_unique<Expression>(ExpressionKind::Null, identifier.span);
        return Type::Undefined;
      }
      Type type = resolveIdentifier(identifier);
      return useNarrowed(expression, type);
    }
    case ExpressionKind::Member: {
      openNamespace(expression);
      if (expression->kind == ExpressionKind::Identifier) {
        return useNarrowed(expression, resolveIdentifier(static_cast<IdentifierExpression &>(*expression)));
      }
      Type type = resolveMember(expression);
      if (expression->kind != ExpressionKind::Member) {
        return type;
      }
      return useNarrowed(expression, type);
    }
    case ExpressionKind::Index:
      if (nameIndex(expression)) {
        return resolve(expression, expected);
      }
      return resolveIndex(expression);
    case ExpressionKind::Array:
      return resolveArray(static_cast<ArrayExpression &>(*expression), expected);
    case ExpressionKind::New:
      return resolveNew(static_cast<NewExpression &>(*expression), expected);
    case ExpressionKind::Template:
      for (ExpressionPointer &part : static_cast<TemplateExpression &>(*expression).parts) {
        if (checkedArguments.erase(part.get()) == 0) {
          checkExpression(part);
        }
        noteBorrowed(*part);
        requireText(part);
      }
      return Type::String;
    case ExpressionKind::Object:
      if (expected != nullptr && expected->isStep) {
        return resolveStep(expression, *expected);
      }
      if (std::optional<Type> record = resolveRecord(expression, expected)) {
        return *record;
      }
      return resolveObject(static_cast<ObjectExpression &>(*expression), expected);
    case ExpressionKind::Function: {
      FunctionContext context;
      const FunctionContext *given = nullptr;
      if (expected != nullptr && expected->kind == TypeKind::Union) {
        const std::vector<Type> &members = expected->alternatives->members;
        auto found = std::find_if(members.begin(), members.end(),
                                  [](Type member) { return member.kind == TypeKind::Function; });
        if (found != members.end()) {
          expected = &*found;
        }
      }
      if (expected != nullptr && expected->kind == TypeKind::Function) {
        context.parameters = expected->signature->parameters;
        context.result = expected->signature->result;
        given = &context;
      }
      static_cast<FunctionExpression &>(*expression).function->isValue = true;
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
      return resolveLogical(static_cast<LogicalExpression &>(*expression), expected);
    }
    case ExpressionKind::Conditional: {
      auto &conditional = static_cast<ConditionalExpression &>(*expression);
      checkCondition(conditional.condition);
      Flow start = flow;
      narrow(flow, *conditional.condition, true);
      narrow(start, *conditional.condition, false);
      checkExpression(conditional.whenTrue, expected);
      Flow whenTrue = std::exchange(flow, start);
      checkExpression(conditional.whenFalse, expected);
      flow = merge(flow, whenTrue);
      if (expected != nullptr && (expected->kind == TypeKind::Object || isMixed(*expected)) &&
          conditional.whenTrue->type != conditional.whenFalse->type) {
        coerce(conditional.whenTrue, *expected);
        coerce(conditional.whenFalse, *expected);
        return *expected;
      }
      return unify(conditional.whenTrue, conditional.whenFalse, conditional.span);
    }
    case ExpressionKind::Assign:
      if (rewriteChange(expression)) {
        return resolve(expression, expected);
      }
      return resolveAssign(expression);
    case ExpressionKind::Update: {
      if (rewriteChange(expression)) {
        return resolve(expression, expected);
      }
      auto &update = static_cast<UpdateExpression &>(*expression);
      Type type = resolveTarget(update.target, true);
      update.target->type = type;
      update.narrowed = narrowedTarget(*update.target, type);
      type = update.narrowed.value_or(type);
      if (!isNumeric(type)) {
        throw CompileError(update.span, "only numbers can be incremented or decremented");
      }
      return type;
    }
    case ExpressionKind::Call: {
      if (isInternalCall(*expression, "%default")) {
        return resolveDefault(expression);
      }
      Type type = resolveCall(expression, expected);
      if (expression->kind == ExpressionKind::Call && static_cast<CallExpression &>(*expression).overload != nullptr) {
        return convertOverload(expression, type);
      }
      return type;
    }
    case ExpressionKind::As:
      return resolveAs(expression);
    case ExpressionKind::Yield:
      return resolveYield(static_cast<YieldExpression &>(*expression));
    case ExpressionKind::Await:
      return resolveAwait(static_cast<AwaitExpression &>(*expression), expected);
    case ExpressionKind::Cast:
      return expression->type;
    case ExpressionKind::Null:
      if (expression->type == Type::Undefined) {
        return Type::Undefined;
      }
      return Type::Null;
    case ExpressionKind::TypeOf:
      if (checkExpression(static_cast<TypeOfExpression &>(*expression).operand) == Type::Void) {
        throw CompileError(expression->span, "a void value has no type to look at");
      }
      return Type::String;
    case ExpressionKind::InstanceOf:
    case ExpressionKind::In:
      return resolveTest(expression);
    case ExpressionKind::NonNull: {
      auto &assertion = static_cast<NonNullExpression &>(*expression);
      Type type = withoutNullish(checkExpression(assertion.operand, expected));
      if (type == Type::Never) {
        throw CompileError(assertion.span, "this is always '" + typeName(assertion.operand->type) + "'");
      }
      return type;
    }
    case ExpressionKind::Chain:
      return resolveChain(static_cast<ChainExpression &>(*expression));
    }
    return Type::Void;
  }

  void completeConsole(const MemberExpression &member) const {
    if (member.property != completionName || member.object->kind != ExpressionKind::Identifier ||
        static_cast<const IdentifierExpression &>(*member.object).name != "console") {
      return;
    }
    for (const char *name : {"log", "info", "debug", "warn", "error", "table"}) {
      suggest(name, std::string(name) + "(...values): void", CompletionKind::Method);
    }
    failSilently(member.span);
  }

  Type resolveIdentifier(IdentifierExpression &identifier) {
    if (identifier.name == completionName) {
      suggestNames();
      failSilently(identifier.span);
    }
    requireValue(identifier.name, identifier.span);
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
    if (symbol->space != nullptr) {
      throw CompileError(identifier.span, "'" + identifier.name + "' is a whole file, so use one of its exports, such as " +
                                              identifier.name + ".name");
    }
    if (symbol->declaration != nullptr || symbol->enumeration != nullptr) {
      throw CompileError(identifier.span, "'" + identifier.name + "' cannot be used as a value");
    }
    if (symbol->function != nullptr) {
      return resolveFunctionReference(identifier, *symbol->function);
    }
    if (symbol->variable == nullptr && isEarly) {
      prepareGlobal(identifier.name, identifier.span.file);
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
    variable->uses++;
    noteVariable(identifier.span, *variable);
    if (variable->isGlobal && currentFunction != nullptr) {
      currentFunction->usedGlobals.insert(variable);
    }
    if (variable->isGlobal && currentFunction == nullptr &&
        variable->globalIndex == std::numeric_limits<size_t>::max() && !variable->isHoisted) {
      if (currentEarly != nullptr) {
        currentEarly->uses.emplace_back(variable, identifier.span);
        return;
      }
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
    if (function.isForeign) {
      throw CompileError(identifier.span, "'" + function.name + "' is a C function, so it can only be called");
    }
    if (function.generic) {
      throw CompileError(identifier.span, "'" + function.name + "' has type parameters, so wrap it in a function first");
    }
    Type type = typeOfFunction(function, identifier.span);
    noteFunction(identifier.span, function);
    identifier.function = &function;
    function.isValue = true;
    if (function.kind == FunctionKind::Closure) {
      noteClosure(function, identifier.span);
      functionReferences.push_back(&identifier);
    } else {
      noteCall(function, identifier.span);
    }
    return type;
  }

  void requireText(ExpressionPointer &pointer) {
    decay(pointer);
    makeText(pointer, false);
    const Expression &expression = *pointer;
    if (isText(expression.type) || isPrintable(expression.type)) {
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
    if (program.isLibrary(span.file)) {
      return;
    }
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
    const std::string &name = static_cast<const IdentifierExpression &>(expression).name;
    requireValue(name, expression.span);
    return lookup(name);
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
    completeStatic(member);
    const Symbol *symbol = symbolOf(*member.object);
    noteSymbol(member.object->span, *symbol);
    std::string name = member.property;
    Span span = member.span;
    if (symbol->enumeration != nullptr) {
      const EnumStatement &enumeration = *symbol->enumeration;
      const EnumMember *found = findEnumMember(enumeration, name);
      if (found == nullptr) {
        throw CompileError(span, "'" + name + "' does not exist in '" + enumeration.name + "'");
      }
      note(span, found->span, name, enumeration.name + "." + name);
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
    checkAccess(field->access, field->owner, name, span);
    auto identifier = std::make_unique<IdentifierExpression>(span, field->variable->name);
    useVariable(*identifier, field->variable);
    expression = std::move(identifier);
    return field->type;
  }

  [[noreturn]] static void failMethodValue(const std::string &name, Span span) {
    throw CompileError(span, "a method cannot be used as a value yet, wrap it in a function such as () => x." + name +
                                 "()");
  }

  const Member &requireMember(const MemberExpression &member, Type type) {
    requireComplete(type, member.span);
    const Member *found = findMember(*type.shape, member.property);
    if (found == nullptr) {
      throw CompileError(member.span, "'" + member.property + "' does not exist on '" + typeName(type) + "'");
    }
    checkAccess(found->access, found->owner, found->name, member.span);
    noteMember(member.span, *found);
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
      noteThrow(*found.method, member.span);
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
    completeConsole(member);
    if (isStaticOwner(*member.object)) {
      return resolveStatic(expression);
    }
    if (isMissing(*member.object)) {
      const std::string &owner = static_cast<IdentifierExpression &>(*member.object).name;
      static const std::map<std::string, double> constants = {
          {"EPSILON", 0x1p-52},          {"MAX_SAFE_INTEGER", 9007199254740991}, {"MIN_SAFE_INTEGER", -9007199254740991},
          {"MAX_VALUE", std::numeric_limits<double>::max()},
          {"MIN_VALUE", std::numeric_limits<double>::denorm_min()},
      };
      static const std::map<std::string, std::string> names = {
          {"POSITIVE_INFINITY", "Infinity"}, {"NEGATIVE_INFINITY", "-Infinity"}, {"NaN", "NaN"}};
      if (auto constant = constants.find(member.property); owner == "Number" && constant != constants.end()) {
        expression = std::make_unique<NumberExpression>(member.span, constantFromDouble(constant->second));
        return checkExpression(expression);
      }
      if (auto named = names.find(member.property); owner == "Number" && named != names.end()) {
        Span span = member.span;
        bool isNegative = named->second[0] == '-';
        expression = std::make_unique<IdentifierExpression>(span, named->second.substr(static_cast<size_t>(isNegative)));
        if (isNegative) {
          expression = std::make_unique<UnaryExpression>(span, UnaryOperator::Negate, std::move(expression));
        }
        return checkExpression(expression);
      }
      throw CompileError(member.span, "cannot find '" + owner + "'");
    }
    allowsPartialThis = true;
    allowsStructValue = true;
    checkExpression(member.object);
    noteRead(*member.object);
    completeMember(member, member.object->type);
    guardOptional(member.object, member.isOptional);
    if (isUserRecord(*member.object)) {
      auto key = std::make_unique<StringExpression>(member.span, member.property);
      return resolveEntry(expression, std::move(member.object), std::move(key));
    }
    Type type = member.object->type;
    if (type.kind == TypeKind::Pointer) {
      return resolvePointerMember(expression);
    }
    if (type.kind == TypeKind::Object) {
      return resolveProperty(member, type);
    }
    if (literalBase(type)) {
      decay(member.object);
      type = member.object->type;
    }
    if (isMixed(type)) {
      return resolveUnionProperty(member, type);
    }
    if (type.isStep) {
      if (member.property == "done") {
        return type.alternatives->members[0];
      }
      if (member.property == "value") {
        return type.alternatives->members[1];
      }
      throw CompileError(member.span, "'" + member.property + "' does not exist on '" + typeName(type) + "'");
    }
    if (type.kind == TypeKind::Tuple && member.property == "length") {
      member.constant = constantFromDouble(static_cast<double>(type.alternatives->members.size()));
      return Type::Number;
    }
    if (!isSequence(type) && type != Type::String) {
      throw CompileError(member.span, "'" + typeName(type) + "' has no properties");
    }
    if (member.indexSpan) {
      throw CompileError(*member.indexSpan, "an index must be a number, not 'string'");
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

  Type resolveStep(ExpressionPointer &expression, Type type) {
    auto &object = static_cast<ObjectExpression &>(*expression);
    std::vector<ExpressionPointer> values(2);
    bool isReversed = false;
    for (ObjectEntry &entry : object.entries) {
      if (entry.isSpread || (entry.name != "done" && entry.name != "value")) {
        throw CompileError(entry.span, "'" + typeName(type) + "' only has 'done' and 'value'");
      }
      size_t position = 0;
      if (entry.name == "value") {
        position = 1;
        isReversed = values[0] == nullptr;
      }
      values[position] = std::move(entry.value);
    }
    Span span = object.span;
    if (values[0] == nullptr) {
      values[0] = std::make_unique<BooleanExpression>(span, false);
    }
    if (values[1] == nullptr) {
      values[1] = std::make_unique<IdentifierExpression>(span, "undefined");
    }
    auto step = std::make_unique<ArrayExpression>(span, std::move(values));
    step->isReversed = isReversed;
    for (size_t index = 0; index < 2; index++) {
      size_t position = index;
      if (isReversed) {
        position = 1 - index;
      }
      checkArgument(step->elements[position], type.alternatives->members[position]);
    }
    expression = std::move(step);
    return type;
  }

  static bool matchesShape(const ObjectExpression &object, const Shape &shape) {
    bool hasSpread = false;
    std::set<std::string> given;
    for (const ObjectEntry &entry : object.entries) {
      if (entry.isSpread) {
        hasSpread = true;
        continue;
      }
      given.insert(entry.name);
      const Member *wanted = findMember(shape, entry.name);
      if (wanted == nullptr) {
        return false;
      }
      std::optional<Type> literal;
      if (entry.value->kind == ExpressionKind::Number) {
        literal = numberLiteral(static_cast<const NumberExpression &>(*entry.value).value.value);
      } else if (entry.value->kind != ExpressionKind::Identifier) {
        literal = literalOf(*entry.value);
      }
      if (literal && literalBase(wanted->type) && !hasAlternative(wanted->type, *literal)) {
        return false;
      }
    }
    for (const Member &member : shape.members) {
      if (!hasSpread && !member.isOptional && !given.contains(member.name)) {
        return false;
      }
    }
    return true;
  }

  Type resolveObject(ObjectExpression &object, const Type *expected) {
    Type chosen = Type::Void;
    if (expected != nullptr && expected->kind == TypeKind::Union) {
      std::vector<Type> shapes;
      for (Type member : expected->alternatives->members) {
        if (member.kind == TypeKind::Object && member.shape->declaration == nullptr) {
          shapes.push_back(member);
        }
      }
      for (Type member : shapes) {
        if (chosen == Type::Void && (shapes.size() == 1 || matchesShape(object, *member.shape))) {
          chosen = member;
        }
      }
      if (chosen == Type::Void && !shapes.empty()) {
        throw CompileError(object.span, "this object does not match any part of '" + typeName(*expected) + "'");
      }
      expected = &chosen;
    }
    Shape *target = nullptr;
    if (expected != nullptr && expected->kind == TypeKind::Object && expected->shape->declaration == nullptr) {
      target = expected->shape;
    }
    std::set<std::string> written;
    std::vector<Member> members;
    auto provide = [&](const std::string &name, Type type, Span span, bool mustMatch) {
      if (target != nullptr) {
        const Member *wanted = findMember(*target, name);
        if (mustMatch && wanted != nullptr && !isPartOf(type, wanted->type) && !widensTo(type, wanted->type)) {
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
      member.isReadonly = isConstant;
      member.span = span;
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
        note(entry.span, entry.span, entry.name, entry.name);
        Type type = checkExpression(entry.value);
        requireElementType(*entry.value);
        if (type == Type::Void) {
          throw CompileError(entry.value->span, "a property cannot have type 'void'");
        }
        provide(entry.name, type, entry.span, false);
        continue;
      }
      if (entry.name == completionName) {
        for (const Member &member : target->members) {
          suggestMember(member);
        }
      }
      const Member *wanted = findMember(*target, entry.name);
      if (wanted == nullptr) {
        throw CompileError(entry.span, "'" + entry.name + "' does not exist on '" + typeName(*expected) + "'");
      }
      noteMember(entry.span, *wanted);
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
      bool isGiven = wanted.isOptional;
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
    if (checkedArguments.erase(position.get()) == 0) {
      checkExpression(position);
    }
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

  static constexpr const char *iteratorName = "[Symbol.iterator]";

  bool isIteratorName(const Expression &expression) const {
    if (expression.kind != ExpressionKind::Member) {
      return false;
    }
    const auto &member = static_cast<const MemberExpression &>(expression);
    return member.property == "iterator" && member.object->kind == ExpressionKind::Identifier &&
           static_cast<const IdentifierExpression &>(*member.object).name == "Symbol" && lookup("Symbol") == nullptr;
  }

  bool nameIndex(ExpressionPointer &expression) const {
    auto &index = static_cast<IndexExpression &>(*expression);
    std::optional<std::string> name;
    if (index.index->kind == ExpressionKind::String) {
      name = static_cast<const StringExpression &>(*index.index).value;
    } else if (isIteratorName(*index.index)) {
      name = iteratorName;
    } else if (index.index->kind == ExpressionKind::Identifier) {
      const Symbol *symbol = lookup(static_cast<const IdentifierExpression &>(*index.index).name);
      if (symbol != nullptr && symbol->variable != nullptr) {
        Type type = symbol->variable->type;
        if (type.kind == TypeKind::Literal && type.literal->base == Type::String) {
          name = type.literal->text;
        }
      }
    }
    if (!name) {
      return false;
    }
    auto member = std::make_unique<MemberExpression>(index.span, std::move(index.object), *name);
    member->isOptional = index.isOptional;
    member->indexSpan = index.index->span;
    expression = std::move(member);
    return true;
  }

  static void openTuple(ExpressionPointer &expression) {
    const std::vector<Type> &elements = expression->type.alternatives->members;
    if (elements.empty()) {
      throw CompileError(expression->span, "this tuple is empty");
    }
    Type list = sequenceOf(TypeKind::FixedArray, unionOf(elements));
    list.length = elements.size();
    insertCast(expression, list);
  }

  Type resolveTupleIndex(IndexExpression &index, Type type) {
    checkExpression(index.index);
    const std::vector<Type> &elements = type.alternatives->members;
    const std::optional<NumericConstant> &position = index.index->constant;
    if (!position && isNumeric(index.index->type)) {
      openTuple(index.object);
      checkedArguments.insert(index.index.get());
      checkPosition(index.index, "an index", true);
      return *index.object->type.element;
    }
    if (!position) {
      throw CompileError(index.index->span, "the position in a tuple must be a number, not '" +
                                                typeName(index.index->type) + "'");
    }
    if (!position->isInteger || position->integer < 0 || position->integer >= static_cast<__int128>(elements.size())) {
      throw CompileError(index.index->span, "'" + typeName(type) + "' has only " + std::to_string(elements.size()) +
                                                " values");
    }
    return elements[static_cast<size_t>(position->integer)];
  }

  bool isLibraryClass(Type type, const std::string &name) const {
    if (type.kind != TypeKind::Object || type.shape->declaration == nullptr) {
      return false;
    }
    const ClassStatement &declaration = *type.shape->declaration;
    return program.isLibrary(declaration.span.file) && declaration.span.file != program.prelude &&
           declaration.name == name;
  }

  Type resolveGroup(ExpressionPointer &expression) {
    auto &index = static_cast<IndexExpression &>(*expression);
    auto member = std::make_unique<MemberExpression>(index.span, std::move(index.object), "groupAt");
    member->isOptional = index.isOptional;
    std::vector<ExpressionPointer> arguments;
    arguments.push_back(std::move(index.index));
    auto call = std::make_unique<CallExpression>(index.span, std::move(member), std::move(arguments));
    CallExpression &result = *call;
    expression = std::move(call);
    return resolveObjectMethod(result, static_cast<MemberExpression &>(*result.callee));
  }

  FunctionStatement &recordFunction(const std::string &name, Type value, Span span) {
    return instantiateFunction(libraryFunction("%object", name), {value}, span);
  }

  bool isEntryCall(const Expression &expression) const {
    if (expression.kind != ExpressionKind::Call || program.isLibrary(expression.span.file)) {
      return false;
    }
    const FunctionStatement *function = static_cast<const CallExpression &>(expression).function;
    return function != nullptr && function->name.starts_with("getEntry<") &&
           sources[function->span.file].path == "<mero:object>";
  }

  static void requireWholeEntry(const AssignExpression &assign) {
    if (assign.operation) {
      throw CompileError(assign.span, "store the record and the key in a const first, then change the entry");
    }
  }

  Type replaceWithRecordCall(ExpressionPointer &expression, const std::string &name, Type value,
                             ExpressionPointer record, ExpressionPointer key) {
    Span span = expression->span;
    Type type = checkExpression(key);
    if (isNumeric(type)) {
      checkedArguments.insert(key.get());
      std::vector<ExpressionPointer> parts;
      parts.push_back(std::move(key));
      key = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "String"),
                                             std::move(parts));
    } else {
      decay(key);
      checkedArguments.insert(key.get());
    }
    checkedArguments.insert(record.get());
    std::vector<ExpressionPointer> arguments;
    arguments.push_back(std::move(record));
    arguments.push_back(std::move(key));
    auto call = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, name),
                                                 std::vector<ExpressionPointer>());
    CallExpression &target = *call;
    expression = std::move(call);
    target.type = callLibrary(target, recordFunction(name, value, span), std::move(arguments));
    return target.type;
  }

  Type resolveEntry(ExpressionPointer &expression, ExpressionPointer record, ExpressionPointer key) {
    Type value = *recordValue(record->type);
    return replaceWithRecordCall(expression, "getEntry", value, std::move(record), std::move(key));
  }

  std::optional<Type> peekType(const Expression &expression) const {
    if (expression.kind == ExpressionKind::Identifier) {
      const std::string &name = static_cast<const IdentifierExpression &>(expression).name;
      const Symbol *symbol = lookup(name);
      if (symbol != nullptr && symbol->variable != nullptr) {
        return symbol->variable->type;
      }
      if (name == "this" && currentClass() != nullptr) {
        return objectOf(currentClass()->shape);
      }
      return std::nullopt;
    }
    if (expression.kind == ExpressionKind::NonNull) {
      return peekType(*static_cast<const NonNullExpression &>(expression).operand);
    }
    if (expression.kind == ExpressionKind::Call) {
      const FunctionStatement *function = static_cast<const CallExpression &>(expression).function;
      if (function != nullptr && function->returnType) {
        return *function->returnType;
      }
      return std::nullopt;
    }
    const Expression *owner = nullptr;
    if (expression.kind == ExpressionKind::Member) {
      owner = static_cast<const MemberExpression &>(expression).object.get();
    } else if (expression.kind == ExpressionKind::Index) {
      owner = static_cast<const IndexExpression &>(expression).object.get();
    } else {
      return std::nullopt;
    }
    std::optional<Type> type = peekType(*owner);
    if (!type) {
      return std::nullopt;
    }
    for (Type member : alternativesOf(*type)) {
      if (std::optional<Type> value = recordValue(member)) {
        return value;
      }
      if (expression.kind == ExpressionKind::Index && isSequence(member)) {
        return *member.element;
      }
      if (expression.kind == ExpressionKind::Member && member.kind == TypeKind::Object) {
        const Member *found = findMember(*member.shape, static_cast<const MemberExpression &>(expression).property);
        if (found != nullptr) {
          return found->type;
        }
      }
    }
    return std::nullopt;
  }

  bool holdsRecord(const Expression &expression) const {
    if (program.isLibrary(expression.span.file) || !program.globals.contains("%object")) {
      return false;
    }
    std::optional<Type> type = peekType(expression);
    if (!type) {
      return false;
    }
    std::vector<Type> members = alternativesOf(*type);
    return std::any_of(members.begin(), members.end(), [this](Type member) { return recordValue(member).has_value(); });
  }

  static ExpressionPointer copySimple(const Expression &expression) {
    Span span = expression.span;
    switch (expression.kind) {
    case ExpressionKind::Identifier:
      return std::make_unique<IdentifierExpression>(span, static_cast<const IdentifierExpression &>(expression).name);
    case ExpressionKind::String:
      return std::make_unique<StringExpression>(span, static_cast<const StringExpression &>(expression).value);
    case ExpressionKind::Number:
      return std::make_unique<NumberExpression>(span, *expression.constant);
    case ExpressionKind::Member: {
      const auto &member = static_cast<const MemberExpression &>(expression);
      ExpressionPointer object = copySimple(*member.object);
      if (!object || member.isOptional) {
        return nullptr;
      }
      return std::make_unique<MemberExpression>(span, std::move(object), member.property);
    }
    case ExpressionKind::Index: {
      const auto &index = static_cast<const IndexExpression &>(expression);
      ExpressionPointer object = copySimple(*index.object);
      ExpressionPointer position = copySimple(*index.index);
      if (!object || !position || index.isOptional) {
        return nullptr;
      }
      return std::make_unique<IndexExpression>(span, std::move(object), std::move(position));
    }
    case ExpressionKind::NonNull: {
      ExpressionPointer operand = copySimple(*static_cast<const NonNullExpression &>(expression).operand);
      if (!operand) {
        return nullptr;
      }
      return std::make_unique<NonNullExpression>(span, std::move(operand));
    }
    default:
      return nullptr;
    }
  }

  bool rewriteChange(ExpressionPointer &expression) {
    if (program.isLibrary(expression->span.file) || !program.globals.contains("%object")) {
      return false;
    }
    bool isUpdate = expression->kind == ExpressionKind::Update;
    std::optional<BinaryOperator> operation;
    std::optional<LogicalOperator> logical;
    Expression *target = nullptr;
    bool isPostfix = false;
    if (isUpdate) {
      auto &update = static_cast<UpdateExpression &>(*expression);
      target = update.target.get();
      isPostfix = !update.isPrefix;
      operation = BinaryOperator::Subtract;
      if (update.isIncrement) {
        operation = BinaryOperator::Add;
      }
    } else {
      auto &assign = static_cast<AssignExpression &>(*expression);
      target = assign.target.get();
      operation = assign.operation;
      logical = assign.logical;
    }
    if ((!operation && !logical) ||
        (target->kind != ExpressionKind::Index && target->kind != ExpressionKind::Member)) {
      return false;
    }
    const Expression *owner = nullptr;
    if (target->kind == ExpressionKind::Index) {
      owner = static_cast<const IndexExpression &>(*target).object.get();
    } else {
      owner = static_cast<const MemberExpression &>(*target).object.get();
    }
    if (isStaticOwner(*owner) || isMissing(*owner)) {
      return false;
    }
    if (!holdsRecord(*owner)) {
      return false;
    }
    ExpressionPointer object = copySimple(*owner);
    if (!object) {
      return false;
    }
    checkExpression(object);
    std::optional<Type> value = recordValue(object->type);
    if (!value) {
      return false;
    }
    Span span = expression->span;
    ExpressionPointer current = copySimple(*target);
    ExpressionPointer place = copySimple(*target);
    if (!current) {
      throw CompileError(target->span, "store the key in a const first, then change the entry");
    }
    ExpressionPointer given;
    if (isUpdate) {
      given = std::make_unique<NumberExpression>(span, constantFromDouble(1));
    } else {
      given = std::move(static_cast<AssignExpression &>(*expression).value);
    }
    if (logical) {
      auto change = std::make_unique<AssignExpression>(span, std::nullopt, std::move(place), std::move(given));
      expression = std::make_unique<LogicalExpression>(span, *logical, std::move(current), std::move(change));
      return true;
    }
    if (*value == Type::Number || *value == Type::String) {
      ExpressionPointer missing = std::make_unique<IdentifierExpression>(span, "NaN");
      if (*value == Type::String) {
        missing = std::make_unique<StringExpression>(span, "undefined");
      }
      current = std::make_unique<LogicalExpression>(span, LogicalOperator::Coalesce, std::move(current), std::move(missing));
    }
    auto sum = std::make_unique<BinaryExpression>(span, *operation, std::move(current), std::move(given));
    expression = std::make_unique<AssignExpression>(span, std::nullopt, std::move(place), std::move(sum));
    if (isPostfix) {
      BinaryOperator opposite = BinaryOperator::Add;
      if (operation == BinaryOperator::Add) {
        opposite = BinaryOperator::Subtract;
      }
      auto one = std::make_unique<NumberExpression>(span, constantFromDouble(1));
      expression = std::make_unique<BinaryExpression>(span, opposite, std::move(expression), std::move(one));
    }
    return true;
  }

  std::optional<Type> resolveRecord(ExpressionPointer &expression, const Type *expected) {
    auto &object = static_cast<ObjectExpression &>(*expression);
    if (program.isLibrary(object.span.file) || !program.globals.contains("%object")) {
      return std::nullopt;
    }
    std::optional<Type> value;
    if (expected != nullptr) {
      for (Type member : alternativesOf(*expected)) {
        if (std::optional<Type> found = recordValue(member)) {
          value = found;
        }
      }
    }
    bool hasKey = std::any_of(object.entries.begin(), object.entries.end(),
                              [](const ObjectEntry &entry) { return entry.key != nullptr; });
    if (!value && !hasKey) {
      return std::nullopt;
    }
    if (!value) {
      std::vector<Type> types;
      for (ObjectEntry &entry : object.entries) {
        Type type = checkExpression(entry.value);
        checkedArguments.insert(entry.value.get());
        if (entry.isSpread) {
          std::optional<Type> held = recordValue(type);
          if (!held) {
            throw CompileError(entry.value->span, "only a Record can be spread next to names that change");
          }
          type = *held;
        }
        types.push_back(widenLiteral(type));
      }
      value = unionOf(types);
    }
    Span span = object.span;
    std::vector<ObjectEntry> entries = std::move(object.entries);
    auto start = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "createRecord"),
                                                  std::vector<ExpressionPointer>());
    start->type = callLibrary(*start, recordFunction("createRecord", *value, span), {});
    expression = std::move(start);
    for (ObjectEntry &entry : entries) {
      ExpressionPointer record = std::move(expression);
      expression = std::make_unique<IdentifierExpression>(entry.span, "record");
      if (entry.isSpread) {
        checkedArguments.insert(record.get());
        std::vector<ExpressionPointer> arguments;
        arguments.push_back(std::move(record));
        arguments.push_back(std::move(entry.value));
        auto call = std::make_unique<CallExpression>(entry.span, std::move(expression), std::vector<ExpressionPointer>());
        call->type = callLibrary(*call, recordFunction("withEntries", *value, entry.span), std::move(arguments));
        expression = std::move(call);
        continue;
      }
      ExpressionPointer key = std::move(entry.key);
      if (!key) {
        key = std::make_unique<StringExpression>(entry.span, entry.name);
      }
      if (isNumeric(checkExpression(key))) {
        checkedArguments.insert(key.get());
        std::vector<ExpressionPointer> parts;
        parts.push_back(std::move(key));
        key = std::make_unique<CallExpression>(entry.span, std::make_unique<IdentifierExpression>(entry.span, "String"),
                                               std::move(parts));
      } else {
        decay(key);
        checkedArguments.insert(key.get());
      }
      checkedArguments.insert(record.get());
      std::vector<ExpressionPointer> arguments;
      arguments.push_back(std::move(record));
      arguments.push_back(std::move(key));
      arguments.push_back(std::move(entry.value));
      auto call = std::make_unique<CallExpression>(entry.span, std::move(expression), std::vector<ExpressionPointer>());
      call->type = callLibrary(*call, recordFunction("withEntry", *value, entry.span), std::move(arguments));
      expression = std::move(call);
    }
    return expression->type;
  }

  std::deque<Type> shapeTypes;
  std::map<std::string, FunctionStatement *> shapeFunctions;

  std::string shapeTypeName(Type type) {
    for (size_t index = 0; index < shapeTypes.size(); index++) {
      if (shapeTypes[index] == type && sharesOrder(shapeTypes[index], type)) {
        return "T" + std::to_string(index);
      }
    }
    shapeTypes.push_back(type);
    return "T" + std::to_string(shapeTypes.size() - 1);
  }

  FunctionStatement &shapeFunction(const std::string &name, const std::function<std::string()> &write) {
    if (auto known = shapeFunctions.find(name); known != shapeFunctions.end()) {
      return *known->second;
    }
    std::string source = "function " + name + write();
    std::map<std::string, Type> names;
    for (size_t index = 0; index < shapeTypes.size(); index++) {
      names["T" + std::to_string(index)] = shapeTypes[index];
    }
    auto shared = std::make_shared<const std::map<std::string, Type>>(std::move(names));
    size_t file = program.globals.at("%object");
    Unit &unit = *units[file];
    Module module = parse(source, file);
    Scope *outer = std::exchange(scope, &unit.root);
    BindingScope environment(*this, shared);
    auto &function = static_cast<FunctionStatement &>(*module.statements[0]);
    prepareSignature(function);
    unit.root.symbols[function.name].function = &function;
    program.functions.push_back(&function);
    program.instances.push_back(std::move(module.statements[0]));
    scope = outer;
    shapeFunctions[name] = &function;
    return function;
  }

  static std::vector<Member> orderFields(const std::vector<Member> &given) {
    std::vector<Member> numbered;
    std::vector<Member> named;
    for (const Member &member : given) {
      if (member.name.starts_with("#")) {
        continue;
      }
      bool isNumber = !member.name.empty() && member.name.size() < 10 &&
                      std::all_of(member.name.begin(), member.name.end(), [](char letter) { return std::isdigit(letter) != 0; }) &&
                      (member.name.size() == 1 || member.name[0] != '0');
      if (isNumber) {
        numbered.push_back(member);
      } else {
        named.push_back(member);
      }
    }
    std::stable_sort(numbered.begin(), numbered.end(), [](const Member &left, const Member &right) {
      return std::stoi(left.name) < std::stoi(right.name);
    });
    numbered.insert(numbered.end(), named.begin(), named.end());
    return numbered;
  }

  std::vector<Member> ownFields(Type type, Span span) {
    if (type.kind != TypeKind::Object || isBuiltInClass(type)) {
      throw CompileError(span, "this needs an object, not '" + typeName(type) + "'");
    }
    requireComplete(type, span);
    std::vector<Member> fields;
    for (const Member &member : declaredMembers(*type.shape)) {
      if (member.kind == MemberKind::Field && member.access == Access::Public) {
        fields.push_back(member);
      }
    }
    return orderFields(fields);
  }

  FunctionStatement &listShape(const std::string &kind, Type type, Span span) {
    std::vector<Member> fields = ownFields(type, span);
    std::string shape = shapeTypeName(type);
    std::vector<Type> types;
    for (const Member &field : fields) {
      if (field.isOptional) {
        types.push_back(withoutUndefined(field.type));
      } else {
        types.push_back(field.type);
      }
    }
    Type value = Type::String;
    if (kind != "keys" && !types.empty()) {
      value = unionOf(types);
    }
    std::string element = shapeTypeName(value);
    if (kind == "entries") {
      element = "[string, " + element + "]";
    }
    FunctionStatement &function = shapeFunction(kind + shape.substr(1), [&]() {
      std::string body = "(value: " + shape + "): (" + element + ")[] {\nconst result: (" + element + ")[] = [];\n";
      for (size_t index = 0; index < fields.size(); index++) {
        std::string name = writtenText(fields[index].name);
        std::string local = "field" + std::to_string(index);
        std::string pushed = name;
        if (kind == "values") {
          pushed = local;
        } else if (kind == "entries") {
          pushed = "[" + name + ", " + local + "]";
        }
        std::string line = "result.push(" + pushed + ");\n";
        if (fields[index].isOptional) {
          line = "if (" + local + " !== undefined) {\n" + line + "}\n";
        }
        if (kind != "keys" || fields[index].isOptional) {
          line = "const " + local + " = value[" + name + "];\n" + line;
        }
        body += line;
      }
      return body + "return result;\n}\n";
    });
    function.keepsFirst = kind != "keys" && !isPlainData(value);
    return function;
  }

  bool isPlainData(Type type) const {
    std::vector<Type> members = alternativesOf(type);
    return std::all_of(members.begin(), members.end(), [](Type member) {
      return member.kind != TypeKind::Object && member.kind != TypeKind::Function && member.kind != TypeKind::Tuple &&
             member.kind != TypeKind::Pointer && !isSequence(member);
    });
  }

  std::string copiedValue(Type type, const std::string &value, Span span) {
    if (isPlainData(type)) {
      return value;
    }
    return copyShape(type, span).name + "(" + value + ")";
  }

  FunctionStatement &copyShape(Type type, Span span) {
    std::string shape = shapeTypeName(type);
    std::string name = "clone" + shape.substr(1);
    if (auto known = shapeFunctions.find(name); known != shapeFunctions.end()) {
      return *known->second;
    }
    shapeFunction(name, [&]() { return "(value: " + shape + "): " + shape + " {\nreturn " + name + "Body(value);\n}\n"; });
    std::string body;
    if (type.kind == TypeKind::Union) {
      std::vector<Type> groups = groupAlternatives(type);
      for (size_t index = 0; index < groups.size(); index++) {
        std::string statement = "return " + copiedValue(groups[index], "value", span) + ";\n";
        if (index + 1 < groups.size()) {
          statement = "if (value instanceof " + shapeTypeName(groups[index]) + ") {\n" + statement + "}\n";
        }
        body += statement;
      }
    } else if (isSequence(type) && type.kind != TypeKind::FixedArray) {
      body = "const result: " + shapeTypeName(*type.element) + "[] = [];\nfor (const item of value) {\nresult.push(" +
             copiedValue(*type.element, "item", span) + ");\n}\nreturn result;\n";
    } else if (type.kind == TypeKind::Tuple) {
      const std::vector<Type> &members = type.alternatives->members;
      body = "return [";
      for (size_t index = 0; index < members.size(); index++) {
        body += copiedValue(members[index], "value[" + std::to_string(index) + "]", span) + ", ";
      }
      body += "];\n";
    } else if (std::optional<Type> held = recordValue(type)) {
      body = "const result = new Dictionary<" + shapeTypeName(*held) +
             ">();\nconst pairs = value.pairs();\nfor (const [name, item] of pairs) {\nresult.put(name, " +
             copiedValue(*held, "item", span) + ");\n}\nfree(pairs);\nreturn result;\n";
    } else if (isLibraryClass(type, "Date")) {
      body = "return new Date(value.getTime());\n";
    } else if (type.kind == TypeKind::Object && type.shape->declaration != nullptr &&
               type.shape->declaration->span.file == program.prelude && type.shape->declaration->bindings) {
      const auto &held = *type.shape->declaration->bindings;
      if (type.shape->name.starts_with("Map<")) {
        body = "const result = new Map<" + shapeTypeName(held.at("K")) + ", " + shapeTypeName(held.at("V")) +
               ">();\nfor (const [key, item] of value) {\nresult.set(" + copiedValue(held.at("K"), "key", span) + ", " +
               copiedValue(held.at("V"), "item", span) + ");\n}\nreturn result;\n";
      } else if (type.shape->name.starts_with("Set<")) {
        body = "const result = new Set<" + shapeTypeName(held.at("T")) + ">();\nfor (const item of value) {\nresult.add(" +
               copiedValue(held.at("T"), "item", span) + ");\n}\nreturn result;\n";
      }
    } else if (type.kind == TypeKind::Object && type.shape->declaration == nullptr) {
      body = "return {\n";
      for (const Member &member : declaredMembers(*type.shape)) {
        std::string field = writtenText(member.name);
        body += field + ": " + copiedValue(member.type, "value[" + field + "]", span) + ",\n";
      }
      body += "};\n";
    }
    if (body.empty()) {
      throw CompileError(span, "'" + typeName(type) + "' cannot be copied with 'structuredClone'");
    }
    shapeFunction(name + "Body", [&]() { return "(value: " + shape + "): " + shape + " {\n" + body + "}\n"; });
    return *shapeFunctions.at(name);
  }

  bool canMakeText(Span span) const {
    return program.globals.contains("%object") && !program.isLibrary(span.file);
  }

  void makeText(ExpressionPointer &pointer, bool isShown) {
    Type type = pointer->type;
    Span span = pointer->span;
    if (isText(type) || isPrintable(type) || !canMakeText(span) || type == Type::Void || type.kind == TypeKind::Pointer) {
      return;
    }
    FunctionStatement *function = nullptr;
    if (isShown) {
      if (isEmptyArray(type)) {
        if (*type.element != Type::Void) {
          requireElementType(*pointer);
        }
        pointer = std::make_unique<StringExpression>(span, "[]");
        checkExpression(pointer);
        return;
      }
      function = &printShape(type, span);
    } else {
      function = &textShape(type, span);
    }
    std::vector<ExpressionPointer> arguments;
    checkedArguments.insert(pointer.get());
    arguments.push_back(std::move(pointer));
    auto call = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "String"),
                                                 std::vector<ExpressionPointer>());
    call->type = callLibrary(*call, *function, std::move(arguments));
    pointer = std::move(call);
  }

  void expandFormat(CallExpression &call) {
    std::vector<ExpressionPointer> &arguments = call.arguments;
    if (arguments.size() < 2 || arguments[0]->kind != ExpressionKind::String || !canMakeText(call.span)) {
      return;
    }
    Span span = arguments[0]->span;
    std::string text = static_cast<const StringExpression &>(*arguments[0]).value;
    auto line = std::make_unique<TemplateExpression>(span);
    std::string plain;
    size_t used = 1;
    for (size_t index = 0; index < text.size(); index++) {
      char code = 0;
      if (text[index] == '%' && index + 1 < text.size()) {
        code = text[index + 1];
      }
      if (code == '%') {
        plain += '%';
        index++;
        continue;
      }
      if (code == 0 || std::string("sdifjoOc").find(code) == std::string::npos || used >= arguments.size()) {
        plain += text[index];
        continue;
      }
      index++;
      ExpressionPointer value = std::move(arguments[used]);
      used++;
      if (code == 'c') {
        continue;
      }
      Type type = checkExpression(value);
      decay(value);
      bool isNumber = isNumeric(value->type);
      if ((code == 'd' || code == 'i' || code == 'f') && !isNumber) {
        throw CompileError(value->span, std::string("'%") + code + "' needs a number, not '" + typeName(type) + "'");
      }
      if (code == 'i') {
        checkedArguments.insert(value.get());
        std::vector<ExpressionPointer> given;
        given.push_back(std::move(value));
        auto whole = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "wholePart"),
                                                      std::vector<ExpressionPointer>());
        whole->type = callLibrary(*whole, libraryFunction("%object", "wholePart"), std::move(given));
        value = std::move(whole);
      }
      if (code == 'j') {
        throw CompileError(value->span, "use JSON.stringify(...) instead of '%j'");
      }
      makeText(value, true);
      checkedArguments.insert(value.get());
      if (!plain.empty()) {
        line->parts.push_back(std::make_unique<StringExpression>(span, std::exchange(plain, "")));
      }
      line->parts.push_back(std::move(value));
    }
    if (used == 1) {
      arguments[0] = std::make_unique<StringExpression>(span, plain);
      return;
    }
    if (!plain.empty()) {
      line->parts.push_back(std::make_unique<StringExpression>(span, plain));
    }
    arguments.erase(arguments.begin() + 1, arguments.begin() + static_cast<ptrdiff_t>(used));
    arguments[0] = std::move(line);
  }

  static bool isNumberList(Type element) {
    std::vector<Type> members = alternativesOf(element);
    return std::all_of(members.begin(), members.end(), [](Type member) { return isNumeric(widenLiteral(member)); });
  }

  static std::string shownName(const std::string &name) {
    bool isPlain = !name.empty() && std::isdigit(name[0]) == 0 &&
                   std::all_of(name.begin(), name.end(), [](char letter) { return std::isalnum(letter) != 0 || letter == '_'; });
    if (isPlain) {
      return writtenText(name + ": ");
    }
    return "`${quoteText(" + writtenText(name) + ", 0)}: `";
  }

  std::string printedValue(Type type, const std::string &value, const std::string &level, Span span) {
    if (type == Type::Number) {
      return "numberText(" + value + ")";
    }
    std::vector<Type> members = alternativesOf(type);
    bool isSimple = std::all_of(members.begin(), members.end(), [](Type member) {
      return (isNumeric(widenLiteral(member)) && member != Type::Number) || widenLiteral(member) == Type::Boolean || isNullish(member) ||
             (member.kind == TypeKind::Enum && isNumeric(underlying(member)));
    });
    if (isSimple) {
      return "`${" + value + "}`";
    }
    if (std::all_of(members.begin(), members.end(), [](Type member) { return widenLiteral(underlying(member)) == Type::String; })) {
      return "quoteText(`${" + value + "}`, printer.indent)";
    }
    return showShape(type, span).name + "(printer, " + value + ", " + level + ")";
  }

  std::string printedFields(Type type, const std::string &open, const std::string &empty, Span span) {
    std::string body = "const parts: string[] = [];\nprinter.indent += 2;\n";
    std::vector<Member> fields;
    for (const Member &member : declaredMembers(*type.shape)) {
      bool isShown = member.kind == MemberKind::Field || type.shape->declaration == nullptr;
      if (!isShown || member.name.starts_with("#") || member.name.starts_with("[")) {
        continue;
      }
      fields.push_back(member);
    }
    fields = orderFields(fields);
    bool canBeEmpty = std::all_of(fields.begin(), fields.end(), [](const Member &member) { return member.isOptional; });
    if (fields.empty()) {
      return "return ownText(\"" + empty + "\");\n";
    }
    for (size_t index = 0; index < fields.size(); index++) {
      std::string local = "field" + std::to_string(index);
      std::string line;
      if (isNullish(fields[index].type)) {
        line = "parts.push(`${" + shownName(fields[index].name) + "}" + typeName(fields[index].type) + "`);\n";
      } else if (fields[index].type.kind == TypeKind::Function) {
        line = "parts.push(`${" + shownName(fields[index].name) + "}[Function: " + fields[index].name + "]`);\n";
      } else {
        Type stored = fields[index].type;
        if (fields[index].isOptional) {
          stored = withoutUndefined(stored);
        }
        line = "const " + local + "text = " + printedValue(stored, local, "level + 1", span) + ";\nparts.push(`${" +
               shownName(fields[index].name) + "}${" + local + "text}`);\nfree(" + local + "text);\n";
        if (fields[index].isOptional) {
          line = "if (" + local + " !== undefined) {\n" + line + "}\n";
        }
        line = "const " + local + " = value[" + writtenText(fields[index].name) + "];\n" + line;
      }
      body += line;
    }
    body += "printer.indent -= 2;\n";
    if (canBeEmpty) {
      body += "if (parts.length === 0) {\nfree(parts);\nreturn ownText(\"" + empty + "\");\n}\n";
    }
    return body + "return printer.finish(parts, " + writtenText(open) + ", \"}\", level + 1, 0, false);\n";
  }

  static std::string enterLevel(const std::string &name) {
    return "if (level > 2) {\nreturn ownText(\"[" + name + "]\");\n}\nprinter.deepest = level + 1;\n";
  }

  static std::string plainName(Type type) {
    std::string name = typeName(type);
    return name.substr(0, name.find('<'));
  }

  std::string listBody(const std::string &item, const std::string &walk, const std::string &open, const std::string &close,
                       const std::string &size, const std::string &kind) {
    return "const parts: string[] = [];\nlet count = 0;\nprinter.indent += 2;\n" + walk + " {\nif (count === 100) {\nbreak;\n}\n" +
           item + "count++;\n}\nprinter.indent -= 2;\nconst rest = " + size +
           " - count;\nif (rest === 1) {\nparts.push(ownText(\"... 1 more item\"));\n} else if (rest > 1) {\n"
           "parts.push(`... ${rest} more items`);\n}\nconst open = `" +
           open + "${padding(0)}`;\ndefer free(open);\nreturn printer.finish(parts, open, \"" + close + "\", level + 1, " + kind +
           ", rest > 0);\n";
  }

  FunctionStatement &showShape(Type type, Span span) {
    std::string shape = shapeTypeName(type);
    std::string name = "show" + shape.substr(1);
    if (auto known = shapeFunctions.find(name); known != shapeFunctions.end()) {
      return *known->second;
    }
    std::string header = "(printer: Printer, value: " + shape + ", level: number): string {\n";
    shapeFunction(name, [&]() { return header + "return " + name + "Body(printer, value, level);\n}\n"; });
    std::string body;
    if (type.kind == TypeKind::Union) {
      std::vector<Type> groups = groupAlternatives(type);
      for (size_t index = 0; index < groups.size(); index++) {
        std::string statement = "return " + printedValue(groups[index], "value", "level", span) + ";\n";
        if (index + 1 < groups.size()) {
          statement = "if (value instanceof " + shapeTypeName(groups[index]) + ") {\n" + statement + "}\n";
        }
        body += statement;
      }
    } else if (isSequence(type)) {
      std::string kind = "2";
      if (isNumberList(*type.element)) {
        kind = "1";
      }
      body = "if (value.length === 0) {\nreturn ownText(\"[]\");\n}\n" + enterLevel("Array") +
             listBody("parts.push(" + printedValue(*type.element, "value[count]", "level + 1", span) + ");\n",
                      "while (count < value.length)", "[", "]", "value.length", kind);
    } else if (type.kind == TypeKind::Tuple) {
      const std::vector<Type> &members = type.alternatives->members;
      std::string kind = "2";
      if (isNumberList(unionOf(members))) {
        kind = "1";
      }
      body = enterLevel("Array") + "const parts: string[] = [];\nprinter.indent += 2;\n";
      for (size_t index = 0; index < members.size(); index++) {
        body += "parts.push(" + printedValue(members[index], "value[" + std::to_string(index) + "]", "level + 1", span) + ");\n";
      }
      body += "printer.indent -= 2;\nreturn printer.finish(parts, \"[\", \"]\", level + 1, " + kind + ", false);\n";
    } else if (type.kind == TypeKind::Function) {
      body = "return ownText(\"[Function (anonymous)]\");\n";
    } else if (std::optional<Type> held = recordValue(type)) {
      body = "const pairs = value.pairs();\ndefer free(pairs);\nif (pairs.length === 0) {\nreturn ownText(\"{}\");\n}\n" +
             enterLevel("Object") +
             "const parts: string[] = [];\nprinter.indent += 2;\nfor (const [key, item] of pairs) {\nconst text = " +
             printedValue(*held, "item", "level + 1", span) +
             ";\nconst label = labelText(key);\nparts.push(`${label}: ${text}`);\nfree(label);\nfree(text);\n}\n"
             "printer.indent -= 2;\nreturn printer.finish(parts, \"{\", \"}\", level + 1, 0, false);\n";
    } else if (isLibraryClass(type, "Date")) {
      body = "if (isNaNTime(value.getTime())) {\nreturn ownText(\"Invalid Date\");\n}\nreturn value.toISOString();\n";
    } else if (isLibraryClass(type, "RegExp")) {
      body = "return `/${value.source}/${value.flags}`;\n";
    } else if (isError(type)) {
      body = "if (value.message === \"\") {\nreturn `[${value.name}]`;\n}\nreturn `[${value.name}: ${value.message}]`;\n";
    } else if (isPromise(type)) {
      body = "return ownText(\"Promise { <pending> }\");\n";
    } else if (type.kind == TypeKind::Object && type.shape->declaration != nullptr &&
               program.isLibrary(type.shape->declaration->span.file)) {
      if (type.shape->name.starts_with("Map<")) {
        const auto &bound = *type.shape->declaration->bindings;
        body = "if (value.size === 0) {\nreturn ownText(\"Map(0) {}\");\n}\n" + enterLevel("Map") +
               listBody("const left = " + printedValue(bound.at("K"), "key", "level + 1", span) + ";\nconst right = " +
                            printedValue(bound.at("V"), "item", "level + 1", span) +
                            ";\nparts.push(`${left} => ${right}`);\nfree(left);\nfree(right);\n",
                        "for (const [key, item] of value)", "Map(${value.size}) {", "}", "value.size", "0");
      } else if (type.shape->name.starts_with("Set<")) {
        const auto &bound = *type.shape->declaration->bindings;
        body = "if (value.size === 0) {\nreturn ownText(\"Set(0) {}\");\n}\n" + enterLevel("Set") +
               listBody("parts.push(" + printedValue(bound.at("T"), "item", "level + 1", span) + ");\n",
                        "for (const item of value)", "Set(${value.size}) {", "}", "value.size", "0");
      } else {
        body = "return ownText(\"" + plainName(type) + " {}\");\n";
      }
    } else if (type.kind == TypeKind::Object) {
      std::string open = "{";
      std::string empty = "{}";
      std::string title = "Object";
      if (type.shape->declaration != nullptr) {
        title = plainName(type);
        open = title + " {";
        empty = title + " {}";
      }
      std::string fields = printedFields(type, open, empty, span);
      if (fields.starts_with("return")) {
        body = fields;
      } else {
        body = enterLevel(title) + fields;
      }
    }
    if (body.empty()) {
      throw CompileError(span, "printing '" + typeName(type) + "' is not supported yet");
    }
    shapeFunction(name + "Body", [&]() { return header + body + "}\n"; });
    return *shapeFunctions.at(name);
  }

  FunctionStatement &printShape(Type type, Span span) {
    std::string shape = shapeTypeName(type);
    std::vector<Type> texts;
    for (Type member : alternativesOf(type)) {
      if (widenLiteral(underlying(member)) == Type::String) {
        texts.push_back(member);
      }
    }
    std::string shown = showShape(type, span).name;
    std::string plain;
    if (!texts.empty()) {
      plain = "if (value instanceof " + shapeTypeName(unionOf(texts)) + ") {\nreturn `${value}`;\n}\n";
    }
    return shapeFunction("print" + shape.substr(1), [&]() {
      return "(value: " + shape + "): string {\n" + plain + "const printer = new Printer();\ndefer free(printer);\nreturn " +
             shown + "(printer, value, 0);\n}\n";
    });
  }

  std::string textValue(Type type, const std::string &value, Span span) {
    if (isText(type) || isPrintable(type)) {
      return "`${" + value + "}`";
    }
    return textShape(type, span).name + "(" + value + ")";
  }

  FunctionStatement &joinShape(Type type, Span span) {
    std::string shape = shapeTypeName(type);
    Type element = *type.element;
    bool canBeMissing = hasNullish(element);
    std::string item = "parts.push(" + textValue(element, "item", span) + ");\n";
    if (canBeMissing) {
      item = "if (item === undefined || item === null) {\nparts.push(padding(0));\n} else {\nparts.push(" +
             textValue(withoutNullish(element), "item", span) + ");\n}\n";
    }
    return shapeFunction("join" + shape.substr(1), [&]() {
      return "(value: " + shape + ", separator: string): string {\nconst parts: string[] = [];\nfor (const item of value) {\n" + item +
             "}\nreturn joinTexts(parts, separator);\n}\n";
    });
  }

  FunctionStatement &textShape(Type type, Span span) {
    std::string shape = shapeTypeName(type);
    std::string name = "text" + shape.substr(1);
    if (auto known = shapeFunctions.find(name); known != shapeFunctions.end()) {
      return *known->second;
    }
    std::string body;
    if (type.kind == TypeKind::Union) {
      std::vector<Type> groups = groupAlternatives(type);
      for (size_t index = 0; index < groups.size(); index++) {
        std::string statement = "return " + textValue(groups[index], "value", span) + ";\n";
        if (index + 1 < groups.size()) {
          statement = "if (value instanceof " + shapeTypeName(groups[index]) + ") {\n" + statement + "}\n";
        }
        body += statement;
      }
    } else if (type.kind == TypeKind::Tuple) {
      const std::vector<Type> &members = type.alternatives->members;
      body = "const parts: string[] = [];\n";
      for (size_t index = 0; index < members.size(); index++) {
        if (isNullish(members[index])) {
          body += "parts.push(padding(0));\n";
        } else {
          body += "parts.push(" + textValue(members[index], "value[" + std::to_string(index) + "]", span) + ");\n";
        }
      }
      body += "return joinTexts(parts, \",\");\n";
    } else if (isSequence(type)) {
      if (isEmptyArray(type)) {
        throw CompileError(span, "this empty array needs a type, such as number[]");
      }
      body = "return " + joinShape(type, span).name + "(value, \",\");\n";
    } else if (type.kind == TypeKind::Object) {
      const Member *method = findMember(*type.shape, "toString");
      if (isError(type)) {
        body = "if (value.message === \"\") {\nreturn `${value.name}`;\n}\nreturn `${value.name}: ${value.message}`;\n";
      } else if (method != nullptr && (method->kind == MemberKind::Method || method->type.kind == TypeKind::Function)) {
        bool isOwned = type.shape->declaration != nullptr && program.isLibrary(type.shape->declaration->span.file);
        if (isOwned) {
          body = "return value.toString();\n";
        } else {
          body = "return `${value.toString()}`;\n";
        }
      } else if (isLibraryClass(type, "RegExp")) {
        body = "return `/${value.source}/${value.flags}`;\n";
      } else if (type.shape->declaration != nullptr && program.isLibrary(type.shape->declaration->span.file) &&
                 !recordValue(type)) {
        body = "return ownText(\"[object " + plainName(type) + "]\");\n";
      } else {
        body = "return ownText(\"[object Object]\");\n";
      }
    } else {
      throw CompileError(span, "'" + typeName(type) + "' cannot be turned into a string yet");
    }
    return shapeFunction(name, [&]() { return "(value: " + shape + "): string {\n" + body + "}\n"; });
  }

  Type callShape(CallExpression &call, FunctionStatement &function) {
    for (ExpressionPointer &argument : call.arguments) {
      if (argument->type != Type::Void) {
        checkedArguments.insert(argument.get());
      }
    }
    return callLibrary(call, function, std::move(call.arguments));
  }

  Type resolveOwnName(CallExpression &call) {
    Type type = call.arguments[0]->type;
    Span span = call.span;
    if (std::optional<Type> value = recordValue(type)) {
      checkedArguments.insert(call.arguments[0].get());
      return callLibrary(call, recordFunction("hasEntry", *value, span), std::move(call.arguments));
    }
    std::vector<Member> fields = ownFields(type, span);
    std::string shape = shapeTypeName(type);
    FunctionStatement &function = shapeFunction("owns" + shape.substr(1), [&]() {
      std::string body = "(value: " + shape + ", name: string): boolean {\n";
      for (const Member &field : fields) {
        std::string name = writtenText(field.name);
        std::string result = "true";
        if (field.isOptional) {
          result = "value[" + name + "] !== undefined";
        }
        body += "if (name === " + name + ") {\nreturn " + result + ";\n}\n";
      }
      return body + "return false;\n}\n";
    });
    return callShape(call, function);
  }

  Type resolveObjectAssign(CallExpression &call) {
    Span span = call.span;
    if (call.arguments.empty()) {
      throw CompileError(span, "'Object.assign' needs an object to change");
    }
    std::vector<ExpressionPointer> sources(std::make_move_iterator(call.arguments.begin() + 1),
                                           std::make_move_iterator(call.arguments.end()));
    ExpressionPointer target = std::move(call.arguments[0]);
    if (sources.empty()) {
      throw CompileError(span, "'Object.assign' needs something to copy from");
    }
    Type type = Type::Void;
    if (target->kind == ExpressionKind::Object && static_cast<const ObjectExpression &>(*target).entries.empty()) {
      Type given = checkExpression(sources[0]);
      checkedArguments.insert(sources[0].get());
      if (recordValue(given)) {
        type = checkExpression(target, &given);
      }
    }
    if (type == Type::Void) {
      type = checkExpression(target);
    }
    std::optional<Type> value = recordValue(type);
    for (size_t index = 0; index < sources.size(); index++) {
      ExpressionPointer source = std::move(sources[index]);
      std::vector<ExpressionPointer> arguments;
      FunctionStatement *function = nullptr;
      if (value) {
        if (checkedArguments.erase(source.get()) == 0) {
          checkExpression(source, &type);
        }
        function = &recordFunction("withEntries", *value, span);
      } else {
        if (checkedArguments.erase(source.get()) == 0) {
          checkExpression(source);
        }
        Type given = source->type;
        std::vector<Member> fields = ownFields(given, source->span);
        ownFields(type, span);
        for (const Member &field : fields) {
          const Member *known = findMember(*type.shape, field.name);
          if (known == nullptr) {
            throw CompileError(source->span, "'" + field.name + "' does not exist on '" + typeName(type) +
                                                 "', use { ...a, ...b } to make an object with more properties");
          }
          if (known->isReadonly) {
            throw CompileError(source->span, "'" + field.name + "' is readonly");
          }
        }
        std::string to = shapeTypeName(type);
        std::string from = shapeTypeName(given);
        function = &shapeFunction("assign" + to.substr(1) + "x" + from.substr(1), [&]() {
          std::string body = "(target: " + to + ", source: " + from + "): " + to + " {\n";
          for (size_t position = 0; position < fields.size(); position++) {
            std::string name = writtenText(fields[position].name);
            std::string local = "field" + std::to_string(position);
            std::string line = "target[" + name + "] = " + local + ";\n";
            if (fields[position].isOptional) {
              line = "if (" + local + " !== undefined) {\n" + line + "}\n";
            }
            body += "const " + local + " = source[" + name + "];\n" + line;
          }
          return body + "return target;\n}\n";
        });
      }
      checkedArguments.insert(target.get());
      checkedArguments.insert(source.get());
      arguments.push_back(std::move(target));
      arguments.push_back(std::move(source));
      if (index + 1 == sources.size()) {
        return callLibrary(call, *function, std::move(arguments));
      }
      auto step = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "assign"),
                                                   std::vector<ExpressionPointer>());
      step->type = callLibrary(*step, *function, std::move(arguments));
      target = std::move(step);
    }
    return type;
  }

  Type resolveGroups(CallExpression &call, bool isRecord) {
    Span span = call.span;
    requireCount(call, "groupBy", 2, 2);
    checkExpression(call.arguments[0]);
    if (!isSequence(call.arguments[0]->type)) {
      throw CompileError(call.arguments[0]->span, "'groupBy' needs an array, not '" + typeName(call.arguments[0]->type) + "'");
    }
    call.arguments[0] = viewList(std::move(call.arguments[0]));
    if (!isRecord) {
      return callLibrary(call, libraryFunction("%array", "groupList"), std::move(call.arguments));
    }
    call.arguments.push_back(std::make_unique<BooleanExpression>(span, false));
    Type result = callLibrary(call, libraryFunction("%object", "groupRecord"), std::move(call.arguments));
    if (returnsOwned(*call.arguments[1], 0)) {
      static_cast<BooleanExpression &>(*call.arguments[2]).value = true;
    }
    return result;
  }

  Type checkPairs(ExpressionPointer &argument) {
    if (argument->kind != ExpressionKind::Array) {
      return checkExpression(argument);
    }
    std::vector<ExpressionPointer> &pairs = static_cast<ArrayExpression &>(*argument).elements;
    bool isListed = !pairs.empty() && std::all_of(pairs.begin(), pairs.end(), [](const ExpressionPointer &pair) {
      return pair->kind == ExpressionKind::Array && static_cast<const ArrayExpression &>(*pair).elements.size() == 2;
    });
    if (!isListed) {
      return checkExpression(argument);
    }
    std::vector<Type> types;
    for (ExpressionPointer &pair : pairs) {
      ExpressionPointer &value = static_cast<ArrayExpression &>(*pair).elements[1];
      types.push_back(widenLiteral(checkExpression(value)));
      checkedArguments.insert(value.get());
    }
    Type expected = sequenceOf(TypeKind::Array, tupleOf({Type::String, unionOf(types)}));
    return checkExpression(argument, &expected);
  }

  std::optional<Type> resolveObjectCall(CallExpression &call) {
    if (program.isLibrary(call.span.file) || !program.globals.contains("%object")) {
      return std::nullopt;
    }
    Span span = call.span;
    std::string name;
    if (call.callee->kind == ExpressionKind::Identifier) {
      name = static_cast<const IdentifierExpression &>(*call.callee).name;
      if (name == "%void") {
        throw CompileError(span, "'void' only works before a statement or a number");
      }
      if (name == "%delete") {
        return resolveDelete(call);
      }
      if (name == "structuredClone" && lookup(name) == nullptr) {
        requireCount(call, name, 1, 1);
        Type type = checkExpression(call.arguments[0]);
        if (isPlainData(type)) {
          throw CompileError(span, "'" + typeName(type) + "' is copied by using it, 'structuredClone' is for objects and arrays");
        }
        return callShape(call, copyShape(type, span));
      }
      if (name != "%names") {
        return std::nullopt;
      }
      name = "keys";
    } else if (call.callee->kind == ExpressionKind::Member) {
      const auto &member = static_cast<const MemberExpression &>(*call.callee);
      std::string owner = builtInOwner(*member.object);
      if (owner == "Map" && member.property == "groupBy") {
        return resolveGroups(call, false);
      }
      if (owner != "Object" || lookup(owner) != nullptr) {
        return std::nullopt;
      }
      name = member.property;
    } else {
      return std::nullopt;
    }
    if (name == "assign") {
      return resolveObjectAssign(call);
    }
    if (name == "groupBy") {
      return resolveGroups(call, true);
    }
    if (name == "fromEntries") {
      requireCount(call, name, 1, 1);
      Type type = checkPairs(call.arguments[0]);
      if (!isSequence(type)) {
        call.arguments[0] = collectValues(std::move(call.arguments[0]), type);
        type = call.arguments[0]->type;
      }
      Type element = *type.element;
      bool isPair = element.kind == TypeKind::Tuple && element.alternatives->members.size() == 2 &&
                    widenLiteral(element.alternatives->members[0]) == Type::String;
      if (!isPair) {
        throw CompileError(call.arguments[0]->span, "'Object.fromEntries' needs [string, value] pairs, not '" + typeName(element) + "'");
      }
      Type value = element.alternatives->members[1];
      call.arguments[0] = viewList(std::move(call.arguments[0]));
      return callLibrary(call, recordFunction("recordFrom", value, span), std::move(call.arguments));
    }
    if (name == "is") {
      requireCount(call, name, 2, 2);
      Type left = checkExpression(call.arguments[0]);
      checkExpression(call.arguments[1], &left);
      if (isNumeric(widenLiteral(left)) && isNumeric(widenLiteral(call.arguments[1]->type))) {
        return callShape(call, libraryFunction("%object", "isSameNumber"));
      }
      Type both = unionOf({widenLiteral(left), widenLiteral(call.arguments[1]->type)});
      return callShape(call, instantiateFunction(libraryFunction("%object", "isSameValue"), {both}, span));
    }
    static const std::set<std::string> known = {"keys",   "values", "entries", "getOwnPropertyNames", "hasOwn"};
    if (!known.contains(name)) {
      throw CompileError(call.callee->span, "'Object." + name + "' is not supported");
    }
    if (name == "hasOwn") {
      requireCount(call, name, 2, 2);
      checkExpression(call.arguments[0]);
      return resolveOwnName(call);
    }
    requireCount(call, name, 1, 1);
    Type type = checkExpression(call.arguments[0]);
    if (name == "getOwnPropertyNames") {
      name = "keys";
    }
    if (std::optional<Type> value = recordValue(type)) {
      static const std::map<std::string, std::string> readers = {
          {"keys", "recordKeys"}, {"values", "recordValues"}, {"entries", "recordEntries"}};
      return callShape(call, recordFunction(readers.at(name), *value, span));
    }
    return callShape(call, listShape(name, type, span));
  }

  Type resolveDelete(CallExpression &call) {
    ExpressionPointer entry = std::move(call.arguments[0]);
    Span span = entry->span;
    checkExpression(entry);
    if (!isEntryCall(*entry)) {
      throw CompileError(span, "only entries of a Record can be deleted, set an optional property to undefined instead");
    }
    auto &read = static_cast<CallExpression &>(*entry);
    std::vector<ExpressionPointer> arguments = std::move(read.arguments);
    Type value = *recordValue(arguments[0]->type);
    checkedArguments.insert(arguments[0].get());
    checkedArguments.insert(arguments[1].get());
    return callLibrary(call, recordFunction("dropEntry", value, span), std::move(arguments));
  }

  Type resolveIndex(ExpressionPointer &expression) {
    auto &index = static_cast<IndexExpression &>(*expression);
    checkExpression(index.object);
    noteRead(*index.object);
    guardOptional(index.object, index.isOptional);
    if (literalBase(index.object->type)) {
      decay(index.object);
    }
    Type type = index.object->type;
    if (hasNullish(type)) {
      throw CompileError(index.span, "'" + typeName(type) + "' can be missing, check it before using an index");
    }
    if (type.kind == TypeKind::Tuple) {
      return resolveTupleIndex(index, type);
    }
    if (isLibraryClass(type, "RegExpMatch")) {
      return resolveGroup(expression);
    }
    if (isUserRecord(*index.object)) {
      return resolveEntry(expression, std::move(index.object), std::move(index.index));
    }
    if (type.kind == TypeKind::Object) {
      throw CompileError(index.span, "the property name in [...] must be known here, use a Map for names that change");
    }
    if (type.kind == TypeKind::Pointer) {
      requireTarget(type, index.span);
    }
    if (!isSequence(type) && type != Type::String && type.kind != TypeKind::Pointer) {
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

  static const Type *expectedTuple(const ArrayExpression &array, const Type *expected) {
    if (expected == nullptr || expected->kind == TypeKind::Tuple) {
      return expected;
    }
    if (expected->kind != TypeKind::Union) {
      return nullptr;
    }
    const Type *found = nullptr;
    for (const Type &member : expected->alternatives->members) {
      if (isSequence(member)) {
        return nullptr;
      }
      if (member.kind == TypeKind::Tuple && member.alternatives->members.size() == array.elements.size() &&
          found == nullptr) {
        found = &member;
      }
    }
    return found;
  }

  bool holdsDifferent(const std::vector<ExpressionPointer> &elements, Type common) const {
    return std::any_of(elements.begin(), elements.end(), [&](const ExpressionPointer &element) {
      Type type = element->type;
      bool isBasic = isNumeric(type) || type == Type::String || type == Type::Boolean;
      bool isKept = isNumeric(common) || common == Type::String || common == Type::Boolean;
      if (!isBasic && !isKept) {
        return !isSequence(type) && !isSequence(common) && type.kind != common.kind && type.kind != TypeKind::Function;
      }
      return type != common && !(isNumeric(type) && isNumeric(common)) && !isMixed(type) && !isMixed(common);
    });
  }

  Type resolveArray(ArrayExpression &array, const Type *expected) {
    const Type *element = nullptr;
    if (isConstant) {
      std::vector<Type> types;
      for (ExpressionPointer &value : array.elements) {
        if (value->kind == ExpressionKind::Spread) {
          throw CompileError(value->span, "a tuple needs its values listed one by one");
        }
        types.push_back(checkExpression(value));
      }
      return tupleOf(std::move(types));
    }
    if (const Type *tuple = expectedTuple(array, expected)) {
      for (size_t index = 0; index < array.elements.size(); index++) {
        ExpressionPointer &value = array.elements[index];
        if (value->kind != ExpressionKind::Spread && index < tuple->alternatives->members.size() &&
            checkedArguments.erase(value.get()) == 0) {
          checkExpression(value, &tuple->alternatives->members[index]);
        }
      }
      coerceTuple(array, *tuple);
      return *tuple;
    }
    if (expected != nullptr && isSequence(*expected)) {
      element = expected->element;
    }
    if (expected != nullptr && expected->kind == TypeKind::Union) {
      for (const Type &member : expected->alternatives->members) {
        if (element == nullptr && isSequence(member)) {
          element = member.element;
        }
      }
    }
    for (ExpressionPointer &value : array.elements) {
      if (checkedArguments.erase(value.get()) > 0) {
        continue;
      }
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
    std::vector<Type> given;
    bool hasMixed = element == nullptr && !program.isLibrary(array.span.file) && holdsDifferent(array.elements, common);
    for (const ExpressionPointer &value : array.elements) {
      given.push_back(value->type);
      hasMixed = hasMixed || isMixed(value->type);
    }
    if (hasMixed) {
      common = unionOf(given);
    }
    if (element != nullptr) {
      common = *element;
    }
    for (ExpressionPointer &value : array.elements) {
      coerceElement(value, common);
    }
    return sequenceOf(TypeKind::Array, common);
  }

  void checkSpread(SpreadExpression &spread) {
    if (checkedArguments.erase(spread.operand.get()) == 0) {
      checkExpression(spread.operand);
    }
    if (spread.operand->type.kind == TypeKind::Tuple && !spread.operand->type.isStep) {
      openTuple(spread.operand);
    }
    Type type = spread.operand->type;
    if (isIterable(type)) {
      spread.operand = collectValues(std::move(spread.operand), type);
      type = spread.operand->type;
    }
    if (type == Type::String) {
      Span span = spread.operand->span;
      checkedArguments.insert(spread.operand.get());
      std::vector<ExpressionPointer> arguments;
      arguments.push_back(std::make_unique<StringExpression>(span, ""));
      auto callee = std::make_unique<MemberExpression>(span, std::move(spread.operand), "split");
      spread.operand = std::make_unique<CallExpression>(span, std::move(callee), std::move(arguments));
      type = checkExpression(spread.operand);
    }
    if (!isSequence(type)) {
      throw CompileError(spread.operand->span, "only arrays can be spread here, not '" + typeName(type) + "'");
    }
    spread.type = *type.element;
  }

  static bool hasDefault(Type type) {
    return hasAlternative(type, Type::Undefined) || isText(type) || (type.kind == TypeKind::FixedArray && hasDefault(*type.element));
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
      noteThrow(*declaration->initializer, span);
      if (declaration->constructor) {
        noteCall(*declaration->constructor, span);
        noteThrow(*declaration->constructor, span);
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

  Type resolvePattern(NewExpression &expression) {
    const std::string &source = static_cast<const StringExpression &>(*expression.arguments[0]).value;
    const std::string &flags = static_cast<const StringExpression &>(*expression.arguments[1]).value;
    Pattern pattern(source, flags);
    if (!pattern.problem.empty()) {
      throw CompileError(expression.span, "this regular expression is not valid: " + pattern.problem);
    }
    ClassStatement &declaration = *units[program.globals.at("RegExp")]->classes.at("RegExp");
    expression.provided = checkConstruct(declaration, expression.arguments, expression.span);
    return objectOf(declaration.shape);
  }

  Type resolveNewClass(NewExpression &expression, const Type *expected) {
    const std::string &name = expression.typeNode.name;
    if (expression.isCached) {
      return resolvePattern(expression);
    }
    Entity found = typeNamed(name, expression.typeNode.span);
    if (found.declaration == nullptr) {
      if (found.namesType() || typeFromName(name)) {
        throw CompileError(expression.span, "'" + name + "' is not a class");
      }
      throw CompileError(expression.span, "cannot find class '" + name + "'");
    }
    requireValue(found, name, expression.span);
    if (isCollection(*found.declaration) && expression.arguments.size() == 1) {
      prepareCollection(expression);
    }
    ClassStatement &declaration = chooseClass(expression, *found.declaration, expected);
    if (declaration.isAbstract) {
      throw CompileError(expression.span, "'" + name + "' is abstract, so it cannot be created directly");
    }
    expression.provided = checkConstruct(declaration, expression.arguments, expression.span);
    return objectOf(declaration.shape);
  }

  bool isCollection(const ClassStatement &declaration) const {
    return declaration.span.file == program.prelude && (declaration.name == "Map" || declaration.name == "Set");
  }

  void prepareCollection(NewExpression &expression) {
    ExpressionPointer &argument = expression.arguments[0];
    if (argument->kind == ExpressionKind::Array) {
      return;
    }
    Type type = checkExpression(argument);
    checkedArguments.insert(argument.get());
    if (!isIterable(type)) {
      return;
    }
    Span span = argument->span;
    std::vector<ExpressionPointer> elements;
    elements.push_back(std::make_unique<SpreadExpression>(span, std::move(argument)));
    argument = std::make_unique<ArrayExpression>(span, std::move(elements));
  }

  void requireKey(Type type, Span span) const {
    for (Type member : alternativesOf(type)) {
      if (member == Type::Void || member.kind == TypeKind::Tuple || member.kind == TypeKind::Slice ||
          member.kind == TypeKind::FixedArray || member.kind == TypeKind::Function || member == Type::Allocator) {
        throw CompileError(span, "'" + typeName(member) + "' values cannot be used as keys in a Map or Set");
      }
    }
  }

  ClassStatement &chooseClass(NewExpression &expression, ClassStatement &declaration, const Type *expected) {
    const std::vector<TypeNode> &nodes = expression.typeNode.arguments;
    if (!declaration.generic) {
      if (!nodes.empty()) {
        throw CompileError(expression.span, "'" + declaration.name + "' does not take type arguments");
      }
      return declaration;
    }
    if (!nodes.empty()) {
      return instantiateClass(declaration, resolveArguments(*declaration.generic, declaration.name, nodes, expression.span),
                              expression.span);
    }
    if (expected != nullptr) {
      for (Type member : alternativesOf(*expected)) {
        if (member.kind == TypeKind::Object && member.shape->origin == declaration.generic.get()) {
          return *member.shape->declaration;
        }
      }
    }
    static const std::vector<Parameter> none;
    const std::vector<Parameter> *parameters = &none;
    if (declaration.constructor) {
      parameters = &declaration.constructor->parameters;
    }
    return instantiateClass(declaration, inferArguments(*declaration.generic, *parameters, expression.arguments,
                                                        declaration.name, nullptr, expression.span),
                            expression.span);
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

  Type convertOverload(ExpressionPointer &expression, Type type) {
    expression->type = type;
    const FunctionStatement &overload = *static_cast<CallExpression &>(*expression).overload;
    Type wanted = *overload.returnType;
    if (wanted == type || wanted == Type::Void || type == Type::Void) {
      return type;
    }
    try {
      coerce(expression, wanted);
    } catch (const CompileError &) {
      if (!canAssert(type, wanted)) {
        throw CompileError(overload.span, "this signature returns '" + typeName(wanted) + "' but the body returns '" +
                                              typeName(type) + "'");
      }
      auto cast = std::make_unique<CastExpression>(expression->span, wanted, std::move(expression));
      cast->isAssertion = true;
      expression = std::move(cast);
    }
    return wanted;
  }

  static bool isUntypedClosure(const Expression &expression) {
    if (expression.kind != ExpressionKind::Function) {
      return false;
    }
    const std::vector<Parameter> &parameters = static_cast<const FunctionExpression &>(expression).function->parameters;
    return parameters.empty() || std::any_of(parameters.begin(), parameters.end(),
                                             [](const Parameter &parameter) { return !parameter.typeNode; });
  }

  bool acceptsArguments(const FunctionStatement &overload, const std::vector<ExpressionPointer> &arguments) {
    size_t minimum = 0;
    for (size_t index = 0; index < overload.parameters.size(); index++) {
      if (overload.parameters[index].isRest) {
        return false;
      }
      if (!overload.parameters[index].defaultValue) {
        minimum = index + 1;
      }
    }
    if (arguments.size() < minimum || arguments.size() > overload.parameters.size()) {
      return false;
    }
    for (size_t index = 0; index < arguments.size(); index++) {
      Type wanted = overload.parameters[index].type;
      if (isUntypedClosure(*arguments[index])) {
        std::vector<Type> members = alternativesOf(wanted);
        if (std::none_of(members.begin(), members.end(), [](Type member) { return member.kind == TypeKind::Function; })) {
          return false;
        }
      } else if (!fitsShape(*arguments[index], wanted) && !satisfies(arguments[index]->type, wanted)) {
        return false;
      }
    }
    return true;
  }

  const FunctionStatement *chooseOverload(std::vector<ExpressionPointer> &arguments, const FunctionStatement &function,
                                          const std::string &name, Span span) {
    std::string given;
    for (ExpressionPointer &argument : arguments) {
      if (argument->kind == ExpressionKind::Spread) {
        throw CompileError(argument->span, "spreading into an overloaded function is not supported yet");
      }
      if (!given.empty()) {
        given += ", ";
      }
      if (isUntypedClosure(*argument)) {
        given += "function";
        continue;
      }
      if (!checkedArguments.contains(argument.get())) {
        checkExpression(argument);
      }
      given += typeName(argument->type);
    }
    for (const std::unique_ptr<FunctionStatement> &overload : function.overloads) {
      if (!acceptsArguments(*overload, arguments)) {
        continue;
      }
      for (size_t index = 0; index < arguments.size(); index++) {
        if (isUntypedClosure(*arguments[index])) {
          checkExpression(arguments[index], &overload->parameters[index].type);
        }
        checkedArguments.erase(arguments[index].get());
        coerce(arguments[index], overload->parameters[index].type);
        checkedArguments.insert(arguments[index].get());
      }
      return overload.get();
    }
    throw CompileError(span, "no version of '" + name + "' takes (" + given + ")");
  }

  size_t checkArguments(std::vector<ExpressionPointer> &arguments, FunctionStatement &function,
                        const std::string &name, Span span) {
    const FunctionStatement *overload = nullptr;
    if (!function.overloads.empty()) {
      overload = chooseOverload(arguments, function, name, span);
    }
    size_t count = matchArguments(arguments, function, name, span);
    chosenOverload = overload;
    return count;
  }

  size_t addOwnership(std::vector<ExpressionPointer> &arguments, const FunctionStatement &function, Span span) const {
    if (!program.isLibrary(function.span.file) || program.isLibrary(span.file)) {
      return 0;
    }
    size_t added = 0;
    for (size_t index = 1; index < function.parameters.size(); index++) {
      if (!function.parameters[index].name.starts_with("ownsCallback") || index > arguments.size()) {
        continue;
      }
      bool isWritten = arguments[index - 1]->kind == ExpressionKind::Function;
      if (arguments[index - 1]->kind == ExpressionKind::Identifier) {
        const Symbol *symbol = lookup(static_cast<const IdentifierExpression &>(*arguments[index - 1]).name);
        isWritten = symbol != nullptr && symbol->function != nullptr;
      }
      arguments.insert(arguments.begin() + static_cast<std::ptrdiff_t>(index),
                       std::make_unique<BooleanExpression>(span, isWritten));
      added++;
    }
    return added;
  }

  size_t matchArguments(std::vector<ExpressionPointer> &arguments, FunctionStatement &function,
                        const std::string &name, Span span) {
    size_t hidden = addOwnership(arguments, function, span);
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
      minimum = std::max(minimum, hidden) - hidden;
      maximum -= hidden;
      count -= hidden;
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
      if (checkedArguments.erase(argument.get()) == 0) {
        checkExpression(argument, &parameters[position].type);
      }
      coerce(argument, parameters[position].type);
      if (position + 1 < parameters.size() && parameters[position + 1].name.starts_with("ownsCallback") && hidden > 0) {
        continue;
      }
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

  Type resolveNew(NewExpression &expression, const Type *expected) {
    if (isBuiltInName(expression.typeNode, "Pointer")) {
      Type type = resolveType(expression.typeNode);
      requireTarget(type, expression.span);
      if (expression.arguments.size() > 1) {
        throw CompileError(expression.span, "'new Pointer' takes at most one count");
      }
      if (!expression.arguments.empty()) {
        checkPosition(expression.arguments[0], "a count", true);
      }
      return type;
    }
    if (expression.typeNode.name != "Array" && expression.typeNode.name != "FixedArray") {
      return resolveNewClass(expression, expected);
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
    openNamespace(target);
    if (target->kind == ExpressionKind::Array || target->kind == ExpressionKind::Object) {
      throw CompileError(target->span, "destructuring here is only allowed as its own statement");
    }
    if (target->kind == ExpressionKind::Index && !nameIndex(target)) {
      auto &index = static_cast<IndexExpression &>(*target);
      target->type = resolveIndex(target);
      if (isEntryCall(*target)) {
        return target->type;
      }
      if (index.object->type.kind == TypeKind::Tuple) {
        throw CompileError(target->span, "a tuple cannot be changed, so create a new one instead");
      }
      if (index.object->type.isReadonly) {
        throw CompileError(target->span, "'" + typeName(index.object->type) + "' cannot be changed");
      }
      if (index.object->type == Type::String) {
        throw CompileError(target->span, "the characters of a string cannot be changed");
      }
      markElementChanged(*index.object);
      return target->type;
    }
    if (target->kind == ExpressionKind::Member) {
      auto &member = static_cast<MemberExpression &>(*target);
      if (!isStaticOwner(*member.object)) {
        if (holdsRecord(*member.object)) {
          checkExpression(member.object);
          bool isRecord = isUserRecord(*member.object);
          checkedArguments.insert(member.object.get());
          if (isRecord) {
            target->type = resolveMember(target);
            return target->type;
          }
        }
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
      const Symbol *entry = lookupEntry(identifier.name);
      bool isDotted = identifier.name.find('.') != std::string::npos;
      if (entry != nullptr && (entry->alias != nullptr || isDotted)) {
        throw CompileError(target->span, "'" + identifier.name + "' is imported, so only its own file can change it");
      }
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
    allowsStructValue = true;
    Type type = checkExpression(member.object);
    noteRead(*member.object);
    completeMember(member, type);
    if (type.kind == TypeKind::Pointer && member.property == "value") {
      return resolvePointerMember(target);
    }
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
      noteThrow(*found.setter, member.span);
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
    if (type == Type::String && unary.operation != UnaryOperator::BitNot) {
      Span span = unary.span;
      std::vector<ExpressionPointer> arguments;
      checkedArguments.insert(unary.operand.get());
      arguments.push_back(std::move(unary.operand));
      unary.operand = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "Number"), std::move(arguments));
      type = checkExpression(unary.operand);
    }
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
    if (isEquality && (isMixed(binary.left->type) || isMixed(binary.right->type))) {
      return resolveMixedEquality(binary);
    }
    if (!isEquality || binary.left->type != binary.right->type) {
      decay(binary.left);
      decay(binary.right);
    }
    bool hasString = binary.left->type == Type::String || binary.right->type == Type::String;
    bool hasVoid = binary.left->type == Type::Void || binary.right->type == Type::Void;
    if (binary.operation == BinaryOperator::Add && hasString && !hasVoid) {
      noteBorrowed(*binary.left);
      noteBorrowed(*binary.right);
      requireText(binary.left);
      requireText(binary.right);
      return Type::String;
    }
    Type type = unify(binary.left, binary.right, binary.span);
    if (binary.operation == BinaryOperator::Equal || binary.operation == BinaryOperator::NotEqual) {
      if (type == Type::Void) {
        throw CompileError(binary.span, "void values cannot be compared");
      }
      if (type.kind == TypeKind::Slice || type.kind == TypeKind::FixedArray || type.kind == TypeKind::Function ||
          type.kind == TypeKind::Tuple) {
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

  std::optional<Type> resolveResize(ExpressionPointer &expression) {
    auto &assign = static_cast<AssignExpression &>(*expression);
    if (assign.operation || assign.target->kind != ExpressionKind::Member || !canMakeText(assign.span) ||
        !program.globals.contains("%array")) {
      return std::nullopt;
    }
    auto &member = static_cast<MemberExpression &>(*assign.target);
    if (member.property != "length") {
      return std::nullopt;
    }
    std::optional<Type> known = peekType(*member.object);
    if (!known || known->kind != TypeKind::Array || known->isReadonly) {
      return std::nullopt;
    }
    Span span = member.span;
    Type type = checkExpression(member.object);
    checkedArguments.insert(member.object.get());
    std::vector<ExpressionPointer> arguments;
    arguments.push_back(std::move(member.object));
    arguments.push_back(std::move(assign.value));
    auto call = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "length"),
                                                 std::vector<ExpressionPointer>());
    Type result = callLibrary(*call, listFunction("resize", {*type.element}, span), std::move(arguments));
    call->type = result;
    expression = std::move(call);
    return result;
  }

  Type resolveAssign(ExpressionPointer &expression) {
    auto &assign = static_cast<AssignExpression &>(*expression);
    if (assign.logical) {
      return resolveLogicalAssign(assign);
    }
    if (std::optional<Type> resized = resolveResize(expression)) {
      return *resized;
    }
    Type type = resolveTarget(assign.target, assign.operation.has_value());
    if (isEntryCall(*assign.target)) {
      requireWholeEntry(assign);
      ExpressionPointer target = std::move(assign.target);
      ExpressionPointer value = std::move(assign.value);
      auto &call = static_cast<CallExpression &>(*target);
      call.isFresh = false;
      std::vector<ExpressionPointer> arguments = std::move(call.arguments);
      Type held = *recordValue(arguments[0]->type);
      checkedArguments.insert(arguments[0].get());
      checkedArguments.insert(arguments[1].get());
      arguments.push_back(std::move(value));
      expression = std::move(target);
      return callLibrary(call, recordFunction("putEntry", held, call.span), std::move(arguments));
    }
    if (assign.operation) {
      assign.target->type = type;
      assign.narrowed = narrowedTarget(*assign.target, type);
      if (assign.narrowed) {
        type = *assign.narrowed;
      }
    }
    allowsStructValue = isStruct(type) && !assign.operation;
    checkExpression(assign.value, &type);
    if (type == Type::String && assign.operation == BinaryOperator::Add && assign.value->type != Type::Void) {
      requireText(assign.value);
      decay(assign.value);
      return type;
    }
    coerce(assign.value, type);
    if (!assign.operation) {
      markAssigned(*assign.target);
    }
    if (!assign.narrowed) {
      assign.target->type = type;
    }
    std::optional<Path> path = pathOf(*assign.target);
    if (path && !assign.operation) {
      narrowAssigned(*path, type, *assign.value);
    }
    if (assign.operation) {
      checkOperands(*assign.operation, type, assign.span);
    }
    if (isStruct(type)) {
      return Type::Void;
    }
    return type;
  }

  static bool isConsoleLog(const Expression &callee) {
    return isConsoleCall(callee, {"log", "info", "debug", "warn", "error"});
  }

  static bool isConsoleCall(const Expression &callee, const std::set<std::string> &names) {
    if (callee.kind != ExpressionKind::Member) {
      return false;
    }
    const auto &member = static_cast<const MemberExpression &>(callee);
    return names.contains(member.property) && member.object->kind == ExpressionKind::Identifier &&
           static_cast<const IdentifierExpression &>(*member.object).name == "console";
  }

  bool isArrayFunction(const Expression &callee, const std::string &name) const {
    if (callee.kind != ExpressionKind::Member) {
      return false;
    }
    const auto &member = static_cast<const MemberExpression &>(callee);
    return member.property == name && member.object->kind == ExpressionKind::Identifier &&
           static_cast<const IdentifierExpression &>(*member.object).name == "Array" && lookup("Array") == nullptr;
  }

  Type resolveArrayTest(ExpressionPointer &expression) {
    auto &call = static_cast<CallExpression &>(*expression);
    if (call.arguments.size() != 1 || call.arguments[0]->kind == ExpressionKind::Spread) {
      throw CompileError(call.span, "'Array.isArray' takes 1 argument but got " + std::to_string(call.arguments.size()));
    }
    if (checkExpression(call.arguments[0]) == Type::Void) {
      throw CompileError(call.arguments[0]->span, "a void value cannot be tested");
    }
    auto test = std::make_unique<TestExpression>(ExpressionKind::InstanceOf, call.span, std::move(call.arguments[0]),
                                                 std::move(call.callee));
    test->wantsArray = true;
    expression = std::move(test);
    return Type::Boolean;
  }

  struct JsonType {
    Type type;
    bool isRead = false;
    std::array<bool, 2> isWrittenBy = {false, false};
    bool hasSchema = false;
    std::string schema;
  };

  std::deque<JsonType> jsonTypes;
  std::string jsonSource;
  Span jsonSpan;

  static std::string writtenText(const std::string &text) {
    static const char *digits = "0123456789abcdef";
    std::string result = "\"";
    for (char letter : text) {
      auto code = static_cast<unsigned char>(letter);
      if (letter == '"' || letter == '\\') {
        result += '\\';
        result += letter;
      } else if (code < 32) {
        result += "\\u00";
        result += digits[code / 16];
        result += digits[code % 16];
      } else {
        result += letter;
      }
    }
    return result + "\"";
  }

  static std::string shownNumber(double value) {
    char buffer[64];
    std::to_chars_result result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    return {buffer, result.ptr};
  }

  static bool sharesOrder(Type left, Type right) {
    if (left.kind != TypeKind::Object) {
      return true;
    }
    const std::vector<Member> &members = left.shape->members;
    return std::equal(members.begin(), members.end(), right.shape->members.begin(), right.shape->members.end(),
                      [](const Member &first, const Member &second) { return first.position == second.position; });
  }

  size_t jsonIndex(Type type) {
    for (size_t index = 0; index < jsonTypes.size(); index++) {
      if (jsonTypes[index].type == type && sharesOrder(jsonTypes[index].type, type)) {
        return index;
      }
    }
    jsonTypes.emplace_back();
    jsonTypes.back().type = type;
    if (type.kind == TypeKind::Enum) {
      Symbol symbol;
      symbol.enumeration = const_cast<EnumStatement *>(enumerations.at(type.enumeration));
      units[program.globals.at("JSON")]->root.symbols["E" + std::to_string(jsonTypes.size() - 1)] = symbol;
    }
    return jsonTypes.size() - 1;
  }

  [[noreturn]] void refuseJson(Type type, const std::string &reason) const {
    throw CompileError(jsonSpan, "'" + typeName(type) + "' " + reason);
  }

  std::optional<Type> mapValue(Type type) const {
    if (type.kind != TypeKind::Object || type.shape->declaration == nullptr) {
      return std::nullopt;
    }
    const ClassStatement &declaration = *type.shape->declaration;
    if (declaration.span.file != program.prelude || !declaration.bindings) {
      return std::nullopt;
    }
    if (std::optional<Type> value = recordValue(type)) {
      return value;
    }
    if (declaration.name != "Map" && !declaration.name.starts_with("Map<")) {
      return std::nullopt;
    }
    if (declaration.bindings->at("K") != Type::String) {
      return std::nullopt;
    }
    return declaration.bindings->at("V");
  }

  std::string schemaPart(Type type) {
    size_t index = jsonIndex(type);
    prepareSchema(index);
    return std::to_string(index);
  }

  static std::string literalSchema(Type type) {
    std::string name = writtenText(typeName(type));
    if (type.literal->base == Type::String) {
      return "[\"text\"," + name + "," + writtenText(type.literal->text) + "]";
    }
    if (type.literal->base == Type::Boolean) {
      return "[\"flag\"," + name + "," + std::to_string(static_cast<int>(type.literal->isTrue)) + "]";
    }
    return "[\"constant\"," + name + "," + shownNumber(type.literal->number) + "]";
  }

  void prepareSchema(size_t index) {
    if (jsonTypes[index].hasSchema) {
      return;
    }
    jsonTypes[index].hasSchema = true;
    Type type = jsonTypes[index].type;
    std::string name = writtenText(typeName(type));
    std::string kind;
    std::string rest;
    if (type == Type::String) {
      kind = "string";
    } else if (type == Type::Number || type == Type::Float32) {
      kind = "number";
    } else if (isInteger(type)) {
      kind = "integer";
      int bits = bitWidth(type);
      if (isSigned(type)) {
        int64_t upper = static_cast<int64_t>((uint64_t(1) << (bits - 1)) - 1);
        rest = "," + std::to_string(-upper - 1) + "," + std::to_string(upper);
      } else {
        rest = ",0," + std::to_string(std::numeric_limits<uint64_t>::max() >> (64 - bits));
      }
    } else if (type == Type::Boolean) {
      kind = "boolean";
    } else if (type == Type::Null) {
      kind = "null";
    } else if (type == Type::Undefined) {
      kind = "undefined";
    } else if (type.kind == TypeKind::Literal) {
      jsonTypes[index].schema = literalSchema(type);
      return;
    } else if (type.kind == TypeKind::Enum) {
      kind = "enum";
      for (const EnumMember &member : enumerations.at(type.enumeration)->members) {
        Type value = numberLiteral(static_cast<double>(member.number));
        if (type.enumeration->isText) {
          value = textLiteral(member.text);
        }
        rest += "," + schemaPart(value);
      }
    } else if (type.kind == TypeKind::Array) {
      kind = "array";
      rest = "," + schemaPart(*type.element);
    } else if (type.kind == TypeKind::FixedArray) {
      kind = "fixed";
      rest = "," + schemaPart(*type.element) + "," + std::to_string(type.length);
    } else if (type.kind == TypeKind::Tuple) {
      kind = "tuple";
      for (Type element : type.alternatives->members) {
        rest += "," + schemaPart(element);
      }
    } else if (type.kind == TypeKind::Union) {
      kind = "union";
      for (Type member : alternativesOf(type)) {
        rest += "," + schemaPart(member);
      }
    } else if (isLibraryClass(type, "JsonValue")) {
      kind = "any";
    } else if (std::optional<Type> value = mapValue(type)) {
      kind = "map";
      rest = "," + schemaPart(*value);
    } else if (type.kind == TypeKind::Object && type.shape->declaration == nullptr) {
      kind = "object";
      for (const Member &member : type.shape->members) {
        if (member.kind != MemberKind::Field || member.type.kind == TypeKind::Function) {
          refuseJson(type, "cannot be read from JSON, because '" + member.name + "' is a function");
        }
        rest += "," + writtenText(member.name) + "," + schemaPart(member.type);
      }
    } else {
      refuseJson(type, "cannot be read from JSON");
    }
    jsonTypes[index].schema = "[\"" + kind + "\"," + name + rest + "]";
  }

  std::string readExpression(Type type, const std::string &node) {
    std::string arguments = "(document, " + node + ")";
    if (type == Type::String) {
      return "readText" + arguments;
    }
    if (type == Type::Number) {
      return "readNumber" + arguments;
    }
    if (type == Type::Number64) {
      return "readInteger" + arguments;
    }
    if (type == Type::Unumber64) {
      return "readUnsigned" + arguments;
    }
    if (type == Type::Float32) {
      return "float32(readNumber" + arguments + ")";
    }
    if (isInteger(type)) {
      return typeName(type) + "(readInteger" + arguments + ")";
    }
    if (type == Type::Boolean) {
      return "readBoolean" + arguments;
    }
    if (type == Type::Null) {
      return "null";
    }
    if (type == Type::Undefined) {
      return "undefined";
    }
    if (type.kind == TypeKind::Literal) {
      if (type.literal->base == Type::String) {
        return writtenText(type.literal->text);
      }
      if (type.literal->base == Type::Boolean) {
        if (type.literal->isTrue) {
          return "true";
        }
        return "false";
      }
      return shownNumber(type.literal->number);
    }
    if (isLibraryClass(type, "JsonValue")) {
      return "new JsonValue" + arguments;
    }
    return "read" + std::to_string(prepareRead(type)) + arguments;
  }

  size_t prepareRead(Type type) {
    size_t index = jsonIndex(type);
    if (jsonTypes[index].isRead) {
      return index;
    }
    jsonTypes[index].isRead = true;
    std::string number = std::to_string(index);
    std::string body;
    if (type.kind == TypeKind::Union) {
      std::vector<Type> members = alternativesOf(type);
      if (hasAlternative(type, Type::Undefined)) {
        body += "if (node < 0) { return undefined; }\n";
      }
      body += "const choice = choiceOf(document, node);\n";
      std::string last;
      for (size_t choice = 0; choice < members.size(); choice++) {
        if (members[choice] == Type::Undefined) {
          continue;
        }
        body += last;
        std::string result = "return " + readExpression(members[choice], "node") + ";";
        last = "if (choice === " + std::to_string(choice) + ") { " + result + " }\n";
        if (choice + 1 == members.size() || (choice + 2 == members.size() && members.back() == Type::Undefined)) {
          last = result + "\n";
        }
      }
      body += last;
    } else if (type.kind == TypeKind::Enum) {
      const std::vector<EnumMember> &members = enumerations.at(type.enumeration)->members;
      body += "const entry = entryOf(document, node);\n";
      for (size_t entry = 0; entry + 1 < members.size(); entry++) {
        body += "if (entry === " + std::to_string(entry) + ") { return E" + number + "." + members[entry].name + "; }\n";
      }
      body += "return E" + number + "." + members.back().name + ";\n";
    } else if (type.kind == TypeKind::Array || type.kind == TypeKind::FixedArray) {
      std::string element = "T" + std::to_string(jsonIndex(*type.element));
      std::string store = "result.push(" + readExpression(*type.element, "child") + ");";
      if (type.kind == TypeKind::Array) {
        body += "const result: " + element + "[] = [];\n";
      } else {
        body += "const result = new FixedArray<" + element + ", " + std::to_string(type.length) + ">();\n";
        store = "result[index] = " + readExpression(*type.element, "child") + ";";
      }
      body += "const count = nodeCount(document, node);\nlet child: number32 = node + 1;\n"
              "for (let index: number32 = 0; index < count; index++) {\n" +
              store + "\nchild = nextNode(document, child);\n}\nreturn result;\n";
    } else if (type.kind == TypeKind::Tuple) {
      std::string values;
      body += "const child0: number32 = node + 1;\n";
      const std::vector<Type> &members = type.alternatives->members;
      for (size_t position = 0; position < members.size(); position++) {
        std::string child = "child" + std::to_string(position);
        if (position > 0) {
          body += "const " + child + " = nextNode(document, child" + std::to_string(position - 1) + ");\n";
        }
        values += readExpression(members[position], child) + ", ";
      }
      body += "return [" + values + "];\n";
    } else if (std::optional<Type> value = mapValue(type)) {
      std::string created = "Map<string, T";
      std::string added = "result.set(";
      if (recordValue(type)) {
        created = "Dictionary<T";
        added = "result.put(";
      }
      body += "const result = new " + created + std::to_string(jsonIndex(*value)) + ">();\n"
              "const count = nodeCount(document, node);\nlet child: number32 = node + 1;\n"
              "for (let index: number32 = 0; index < count; index++) {\nif (!isSkipped(document, child)) {\n"
              + added + "readText(document, child), " +
              readExpression(*value, "child + 1") +
              ");\n}\nchild = nextNode(document, child + 1);\n}\nreturn result;\n";
    } else {
      std::string values;
      const std::vector<Member> &members = type.shape->members;
      for (size_t field = 0; field < members.size(); field++) {
        std::string node = "memberAt(document, node, " + std::to_string(field) + ")";
        values += writtenText(members[field].name) + ": " + readExpression(members[field].type, node) + ",\n";
      }
      body += "return {\n" + values + "};\n";
    }
    jsonSource += "function read" + number + "(document: unumber64, node: number32): T" + number + " {\n" + body + "}\n";
    return index;
  }

  std::string writeStatement(Type type, const std::string &value) {
    std::string arguments = "(writer, " + value + ");";
    Type plain = widenLiteral(type);
    if (plain == Type::String || (type.kind == TypeKind::Enum && type.enumeration->isText)) {
      return "putText" + arguments;
    }
    if (plain == Type::Boolean) {
      return "putBoolean" + arguments;
    }
    if (plain == Type::Number || plain == Type::Float32 || type.kind == TypeKind::Enum) {
      return "putNumber" + arguments;
    }
    if (plain == Type::Unumber64) {
      return "putUnsigned" + arguments;
    }
    if (isInteger(plain)) {
      return "putInteger" + arguments;
    }
    if (isNullish(type)) {
      return "putNull(writer);";
    }
    if (isLibraryClass(type, "JsonValue")) {
      return value + ".write(writer);";
    }
    std::string number = std::to_string(prepareWrite(type));
    if (picksNames) {
      return "pick" + number + "(writer, " + value + ", names);";
    }
    return "write" + number + arguments;
  }

  static std::vector<Type> groupAlternatives(Type type) {
    std::vector<std::vector<Type>> groups;
    for (Type member : alternativesOf(type)) {
      auto known = std::find_if(groups.begin(), groups.end(), [&](const std::vector<Type> &group) {
        return widenLiteral(group[0]) == widenLiteral(member);
      });
      if (known == groups.end()) {
        groups.push_back({member});
      } else {
        known->push_back(member);
      }
    }
    std::vector<Type> result;
    for (const std::vector<Type> &group : groups) {
      result.push_back(unionOf(group));
    }
    return result;
  }

  bool picksNames = false;

  const Member *jsonMethod(Type type) const {
    if (type.kind != TypeKind::Object) {
      return nullptr;
    }
    const Member *member = findMember(*type.shape, "toJSON");
    if (member == nullptr || member->kind != MemberKind::Method) {
      return nullptr;
    }
    return member;
  }

  size_t prepareWrite(Type type) {
    size_t index = jsonIndex(type);
    bool &isWritten = jsonTypes[index].isWrittenBy[static_cast<size_t>(picksNames)];
    if (isWritten) {
      return index;
    }
    isWritten = true;
    std::string number = std::to_string(index);
    std::string body;
    if (type.kind == TypeKind::Union) {
      std::vector<Type> groups = groupAlternatives(type);
      for (size_t group = 0; group < groups.size(); group++) {
        std::string statement;
        if (groups[group].kind == TypeKind::Union) {
          statement = writeStatement(widenLiteral(alternativesOf(groups[group])[0]), "value");
        } else {
          statement = writeStatement(groups[group], "value");
        }
        if (group + 1 < groups.size()) {
          statement = "if (value instanceof T" + std::to_string(jsonIndex(groups[group])) + ") {\n" + statement + "\nreturn;\n}";
        }
        body += statement + "\n";
      }
    } else if (isSequence(type)) {
      body += "openList(writer, false);\nfor (let index = 0; index < value.length; index++) {\n" +
              writeStatement(*type.element, "value[index]") + "\n}\ncloseList(writer, false);\n";
    } else if (type.kind == TypeKind::Tuple) {
      body += "openList(writer, false);\n";
      const std::vector<Type> &members = type.alternatives->members;
      for (size_t position = 0; position < members.size(); position++) {
        body += writeStatement(members[position], "value[" + std::to_string(position) + "]") + "\n";
      }
      body += "closeList(writer, false);\n";
    } else if (isLibraryClass(type, "Date")) {
      body += "const text = value.toJSON();\nif (text === null) {\nputNull(writer);\nreturn;\n}\n"
              "putText(writer, text);\nfree(text);\n";
    } else if (const Member *method = jsonMethod(type)) {
      ensureReturnType(*method->method, jsonSpan);
      Type result = *method->method->returnType;
      body += "const changed = value.toJSON();\n" + writeStatement(result, "changed") + "\n";
      if (isBuiltInClass(type) && result == Type::String) {
        body += "free(changed);\n";
      }
    } else if (std::optional<Type> inner = mapValue(type)) {
      std::string statement = writeStatement(*inner, "entry");
      if (hasAlternative(*inner, Type::Undefined)) {
        statement = "if (entry !== undefined) {\nputName(writer, name);\n" +
                    writeStatement(withoutUndefined(*inner), "entry") + "\n}";
      } else {
        statement = "putName(writer, name);\n" + statement;
      }
      if (picksNames) {
        statement = "if (names.includes(name)) {\n" + statement + "\n}";
      }
      std::string source = "value";
      if (recordValue(type)) {
        source = "pairs";
        body += "const pairs = value.pairs();\ndefer free(pairs);\n";
      }
      body += "openList(writer, true);\nfor (const [name, entry] of " + source + ") {\n" + statement +
              "\n}\ncloseList(writer, true);\n";
    } else if (type.kind == TypeKind::Object && !isBuiltInClass(type)) {
      body += "openList(writer, true);\n";
      std::string picked;
      size_t field = 0;
      for (const Member &member : orderFields(declaredMembers(*type.shape))) {
        if (member.kind != MemberKind::Field || member.type.kind == TypeKind::Function || member.type == Type::Undefined) {
          continue;
        }
        std::string name = "field" + std::to_string(field);
        field++;
        std::string statement = "putName(writer, " + writtenText(member.name) + ");\n" +
                                writeStatement(withoutUndefined(member.type), name) + "\n";
        if (member.type != Type::Null) {
          body += "const " + name + " = value[" + writtenText(member.name) + "];\n";
        }
        if (hasAlternative(member.type, Type::Undefined)) {
          statement = "if (" + name + " !== undefined) {\n" + statement + "}\n";
        }
        if (picksNames) {
          statement = "if (wanted === " + writtenText(member.name) + ") {\n" + statement + "}\n";
          picked += statement;
        } else {
          body += statement;
        }
      }
      if (picksNames) {
        body += "for (const wanted of names) {\n" + picked + "}\n";
      }
      body += "closeList(writer, true);\n";
    } else {
      refuseJson(type, "cannot be turned into JSON");
    }
    if (picksNames) {
      jsonSource += "function pick" + number + "(writer: unumber64, value: T" + number + ", names: Slice<string>): void {\n" + body + "}\n";
    } else {
      jsonSource += "function write" + number + "(writer: unumber64, value: T" + number + "): void {\n" + body + "}\n";
    }
    return index;
  }

  bool isBuiltInClass(Type type) const {
    return type.shape->declaration != nullptr && program.isLibrary(type.shape->declaration->span.file) &&
           !derivesFrom(type.shape->declaration, program.errorClass);
  }

  FunctionStatement &finishJson(const std::string &name) {
    size_t file = program.globals.at("JSON");
    Unit &unit = *units[file];
    if (!jsonSource.empty()) {
      std::map<std::string, Type> names;
      for (size_t index = 0; index < jsonTypes.size(); index++) {
        names["T" + std::to_string(index)] = jsonTypes[index].type;
      }
      auto shared = std::make_shared<const std::map<std::string, Type>>(std::move(names));
      Module module = parse(std::exchange(jsonSource, ""), file);
      Scope *outer = std::exchange(scope, &unit.root);
      BindingScope environment(*this, shared);
      for (StatementPointer &statement : module.statements) {
        auto &function = static_cast<FunctionStatement &>(*statement);
        prepareSignature(function);
        unit.root.symbols[function.name].function = &function;
        program.functions.push_back(&function);
        program.instances.push_back(std::move(statement));
      }
      scope = outer;
      program.jsonSchema = "[";
      for (const JsonType &known : jsonTypes) {
        if (program.jsonSchema.size() > 1) {
          program.jsonSchema += ",";
        }
        if (known.schema.empty()) {
          program.jsonSchema += "[]";
        } else {
          program.jsonSchema += known.schema;
        }
      }
      program.jsonSchema += "]";
    }
    return *unit.root.symbols.at(name).function;
  }

  Type pickNames(CallExpression &call, Type type) {
    std::string number = std::to_string(jsonIndex(type));
    std::string target = "stringifyPicked" + number;
    std::string indent = "width: number = 0";
    std::string options = "width, \"\"";
    if (call.arguments.size() > 2) {
      Type given = checkExpression(call.arguments[2]);
      checkedArguments.insert(call.arguments[2].get());
      if (widenLiteral(given) == Type::String) {
        target += "Text";
        indent = "indent: string";
        options = "0, indent";
      }
    }
    if (!units[program.globals.at("JSON")]->root.symbols.contains(target)) {
      std::string statement = writeStatement(type, "value");
      jsonSource += "function " + target + "(value: T" + number + ", names: Slice<string>, " + indent + "): string {\n"
                    "const writer = openJson(" + options + ");\n" + statement + "\nreturn closeJson(writer);\n}\n";
    }
    return resolveFunctionCall(call, finishJson(target));
  }

  std::optional<Type> resolveJson(CallExpression &call, const Type *expected) {
    if (call.callee->kind != ExpressionKind::Identifier || !program.globals.contains("JSON")) {
      return std::nullopt;
    }
    const std::string &name = static_cast<const IdentifierExpression &>(*call.callee).name;
    const Symbol *symbol = lookup(name);
    if (symbol == nullptr || symbol->function == nullptr || symbol->function->span.file != program.globals.at("JSON") ||
        (program.isLibrary(call.span.file) && sources[call.span.file].path != "<mero:test>")) {
      return std::nullopt;
    }
    jsonSpan = call.span;
    std::vector<ExpressionPointer> &arguments = call.arguments;
    if (symbol->function->name == "parse") {
      requireCount(call, "JSON.parse", 1, 1);
      if (call.typeArguments.size() > 1) {
        throw CompileError(call.span, "JSON.parse takes one type");
      }
      Type type = objectOf(units[program.globals.at("JSON")]->classes.at("JsonValue")->shape);
      if (!call.typeArguments.empty()) {
        type = resolveType(call.typeArguments[0]);
        call.typeArguments.clear();
      } else if (expected != nullptr && *expected != Type::Void) {
        type = *expected;
      }
      if (hasAlternative(type, Type::Undefined)) {
        type = withoutUndefined(type);
      }
      size_t index = jsonIndex(type);
      prepareSchema(index);
      std::string number = std::to_string(index);
      std::string target = "parse" + number;
      if (!units[program.globals.at("JSON")]->root.symbols.contains(target)) {
        std::string value = readExpression(type, "0");
        jsonSource += "function " + target + "(text: string): T" + number + " {\nconst document = openChecked(text, " +
                      number + ");\ndefer closeDocument(document);\nreturn " + value + ";\n}\n";
      }
      return resolveFunctionCall(call, finishJson(target));
    }
    if (symbol->function->name != "stringify") {
      return std::nullopt;
    }
    requireCount(call, "JSON.stringify", 1, 3);
    Type type = checkExpression(arguments[0]);
    requireElementType(*arguments[0]);
    checkedArguments.insert(arguments[0].get());
    if (hasAlternative(type, Type::Undefined) || type == Type::Void) {
      refuseJson(type, "can be undefined, which JSON cannot hold");
    }
    if (arguments.size() > 1) {
      if (arguments[1]->kind == ExpressionKind::Function) {
        throw CompileError(arguments[1]->span, "a function cannot be used here, because its result can have any type, so write a list of names or null");
      }
      Type wanted = Type::Void;
      if (arguments[1]->kind != ExpressionKind::Array) {
        wanted = checkExpression(arguments[1]);
      }
      if (isNullish(wanted)) {
        arguments.erase(arguments.begin() + 1);
      } else {
        picksNames = true;
      }
    }
    struct Restore {
      bool &flag;
      ~Restore() { flag = false; }
    } restore{picksNames};
    if (picksNames) {
      return pickNames(call, type);
    }
    if (arguments.size() == 2) {
      Type indent = checkExpression(arguments[1]);
      checkedArguments.insert(arguments[1].get());
      if (widenLiteral(indent) == Type::String) {
        arguments.insert(arguments.begin() + 1,
                         std::make_unique<NumberExpression>(arguments[1]->span, constantFromDouble(0)));
      }
    }
    size_t index = jsonIndex(type);
    std::string number = std::to_string(index);
    std::string target = "stringify" + number;
    if (!units[program.globals.at("JSON")]->root.symbols.contains(target)) {
      std::string statement = writeStatement(type, "value");
      jsonSource += "function " + target + "(value: T" + number + ", width: number = 0, indent: string = \"\"): string {\n"
                    "const writer = openJson(width, indent);\n" + statement + "\nreturn closeJson(writer);\n}\n";
    }
    return resolveFunctionCall(call, finishJson(target));
  }

  Type resolveCall(ExpressionPointer &expression, const Type *expected = nullptr) {
    auto &call = static_cast<CallExpression &>(*expression);
    if (call.callee->kind == ExpressionKind::Index) {
      nameIndex(call.callee);
    }
    if (call.callee->kind == ExpressionKind::Member) {
      completeConsole(static_cast<const MemberExpression &>(*call.callee));
    } else if (call.callee->kind == ExpressionKind::Identifier &&
               static_cast<const IdentifierExpression &>(*call.callee).name == completionName) {
      suggestNames();
      failSilently(call.callee->span);
    }
    openNamespace(call.callee);
    if (std::optional<Type> result = resolveJson(call, expected)) {
      return *result;
    }
    if (isArrayFunction(*call.callee, "isArray")) {
      return resolveArrayTest(expression);
    }
    if (std::optional<Type> result = resolveStaticCall(expression)) {
      return *result;
    }
    if (isConsoleCall(*call.callee, {"table"}) && lookup("console") == nullptr && canMakeText(call.span)) {
      drawTable(call);
      return resolveConsoleLog(call);
    }
    if (isConsoleLog(*call.callee) && lookup("console") == nullptr) {
      return resolveConsoleLog(call);
    }
    if (std::optional<Type> result = resolvePromiseCall(call)) {
      return *result;
    }
    if (isSuper(*call.callee)) {
      return resolveSuperConstructor(call);
    }
    if (call.callee->kind == ExpressionKind::Member) {
      return resolveMethod(call);
    }
    if (call.callee->kind == ExpressionKind::Identifier) {
      const std::string name = static_cast<IdentifierExpression &>(*call.callee).name;
      requireValue(name, call.callee->span);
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
        noteFunction(call.callee->span, *symbol->function);
        return resolveFunctionCall(call, *symbol->function);
      }
    }
    return resolveValueCall(call);
  }

  void shareBase(ExpressionPointer &object, const std::string &method) {
    Type type = object->type;
    if (type.kind != TypeKind::Union || type.alternatives->members[0].kind != TypeKind::Object) {
      return;
    }
    const ClassStatement *candidate = type.alternatives->members[0].shape->declaration;
    for (; candidate != nullptr; candidate = candidate->base) {
      Type shared = objectOf(candidate->shape);
      if (findMember(*candidate->shape, method) != nullptr && widensUnion(type, shared)) {
        coerce(object, shared);
        return;
      }
    }
  }

  Type resolveValueCall(CallExpression &call) {
    checkExpression(call.callee);
    guardOptional(call.callee, call.isOptional);
    Type type = call.callee->type;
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
      noteThrow(*variable->function, call.span);
      call.provided = checkArguments(call.arguments, *variable->function, variable->name, call.span);
      return *variable->function->returnType;
    }
    if (call.callee->kind == ExpressionKind::Function) {
      markCallback(*call.callee);
      call.callKind = CallKind::Function;
      call.function = static_cast<const FunctionExpression &>(*call.callee).function.get();
      noteThrow(*call.function, call.span);
      call.provided = checkArguments(call.arguments, *call.function, call.function->name, call.span);
      return type.signature->result;
    }
    call.callKind = CallKind::Value;
    noteValueCall(call.span);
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
    FunctionStatement *constructor = findConstructor(currentFunction->owner->base);
    for (size_t index = 0; index < call.provided; index++) {
      if (call.arguments[index]->kind == ExpressionKind::Identifier && call.arguments[index]->type == Type::String) {
        Variable *variable = static_cast<const IdentifierExpression &>(*call.arguments[index]).variable;
        noteBorrowed(*call.arguments[index]);
        forwardedTexts.push_back({variable, constructor, index});
      }
    }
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
    FunctionStatement &method = chooseFunction(call, *found.method);
    ensureReturnType(method, call.span);
    noteCall(method, call.span);
    noteThrow(method, call.span);
    call.callKind = CallKind::SuperMethod;
    call.function = &method;
    call.provided = checkArguments(call.arguments, method, found.name, call.span);
    static const std::set<std::string> views = {"keys", "values", "entries"};
    call.isFresh = method.isGenerator || isLibraryResult(method) ||
                   (method.span.file == program.prelude && views.contains(found.name));
    call.overload = chosenOverload;
    return *method.returnType;
  }

  Type resolveBodyMethod(CallExpression &call, MemberExpression &member) {
    Span span = call.span;
    requireCount(call, member.property, 0, 0);
    bool isOwner = member.object->kind == ExpressionKind::Await;
    checkedArguments.insert(member.object.get());
    std::vector<ExpressionPointer> arguments;
    Type response = member.object->type;
    arguments.push_back(std::move(member.object));
    arguments.push_back(std::make_unique<BooleanExpression>(span, isOwner));
    if (member.property == "text") {
      FunctionStatement &function = *units[response.shape->declaration->span.file]->root.symbols.at("takeText").function;
      return callLibrary(call, function, std::move(arguments));
    }
    jsonSpan = span;
    Type type = objectOf(units[program.globals.at("JSON")]->classes.at("JsonValue")->shape);
    if (!call.typeArguments.empty()) {
      type = resolveType(call.typeArguments[0]);
    } else if (bodyType) {
      type = withoutUndefined(*bodyType);
    }
    size_t index = jsonIndex(type);
    prepareSchema(index);
    std::string number = std::to_string(index);
    std::string target = "body" + number;
    if (!units[program.globals.at("JSON")]->root.symbols.contains(target)) {
      std::string value = readExpression(type, "0");
      std::string given = std::to_string(jsonIndex(response));
      jsonSource += "async function " + target + "(response: T" + given + ", isOwner: boolean): Promise<T" + number +
                    "> {\ndefer {\nif (isOwner) {\nfree(response);\n}\n}\nconst document = openChecked(response.body, " +
                    number + ");\ndefer closeDocument(document);\nreturn " + value + ";\n}\n";
    }
    return callLibrary(call, finishJson(target), std::move(arguments));
  }

  [[noreturn]] static void refusePromiseMethod(const MemberExpression &member) {
    const std::string &name = member.property;
    if (name == "then") {
      throw CompileError(member.span, "promises have no 'then' in Mero, use 'await'");
    }
    if (name == "catch" || name == "finally") {
      throw CompileError(member.span, "promises have no '" + name + "' in Mero, use 'await' inside 'try'");
    }
    throw CompileError(member.span, "'" + name + "' does not exist on '" + typeName(member.object->type) + "'");
  }

  Type resolveObjectMethod(CallExpression &call, MemberExpression &member) {
    if (isPromise(member.object->type)) {
      refusePromiseMethod(member);
    }
    if (isLibraryClass(member.object->type, "FetchResponse") && !program.isLibrary(call.span.file) &&
        (member.property == "json" || member.property == "text")) {
      return resolveBodyMethod(call, member);
    }
    if (member.property == "hasOwnProperty" && canMakeText(call.span) &&
        findMember(*member.object->type.shape, member.property) == nullptr) {
      requireCount(call, member.property, 1, 1);
      call.arguments.insert(call.arguments.begin(), std::move(member.object));
      return resolveOwnName(call);
    }
    const Member &found = requireMember(member, member.object->type);
    if (found.kind != MemberKind::Method) {
      return resolveValueCall(call);
    }
    if (found.method == nullptr) {
      call.callKind = CallKind::Interface;
      noteValueCall(call.span);
      checkSignature(call.arguments, *found.type.signature, "'" + found.name + "'", call.span);
      return found.type.signature->result;
    }
    FunctionStatement &method = chooseFunction(call, *found.method);
    ensureReturnType(method, call.span);
    noteMethodCall(method, call.span);
    noteThrow(method, call.span);
    call.callKind = CallKind::Method;
    call.function = &method;
    noteReceiver(*member.object, method);
    call.provided = checkArguments(call.arguments, method, found.name, call.span);
    static const std::set<std::string> views = {"keys", "values", "entries"};
    call.isFresh = method.isGenerator || isLibraryResult(method) ||
                   (method.span.file == program.prelude && views.contains(found.name));
    call.overload = chosenOverload;
    return *method.returnType;
  }

  Type resolveStaticMethod(CallExpression &call, const MemberExpression &member) {
    completeStatic(member);
    const Symbol *symbol = symbolOf(*member.object);
    noteSymbol(member.object->span, *symbol);
    if (symbol->declaration != nullptr) {
      if (FunctionStatement *method = findStaticMethod(symbol->declaration, member.property)) {
        checkAccess(method->access, method->owner, method->name, member.span);
        noteFunction(member.span, *method);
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
    FunctionStatement *function = closureOf(*argument);
    if (function == nullptr && argument->kind == ExpressionKind::Identifier) {
      const Variable *variable = static_cast<const IdentifierExpression &>(*argument).variable;
      if (variable != nullptr) {
        function = variable->function;
      }
    }
    if (function != nullptr) {
      noteThrow(*function, argument->span);
    } else {
      noteValueCall(argument->span);
    }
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
      call.isFresh = start == Type::String && call.arguments[1]->kind == ExpressionKind::String &&
                     returnsOwned(*call.arguments[0], 0);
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
    if (checkedArguments.erase(argument.get()) == 0) {
      checkExpression(argument, &type);
    }
    coerce(argument, type);
  }

  std::optional<Type> resolveBuiltin(CallExpression &call, const std::string &name) {
    if (name == "CString") {
      if (call.arguments.size() != 1) {
        throw CompileError(call.span, "'CString' takes 1 argument");
      }
      checkArgument(call.arguments[0], Type::String);
      noteBorrowed(*call.arguments[0]);
      return useBuiltin(call, Builtin::PointerCopy, sequenceOf(TypeKind::Pointer, Type::Unumber8));
    }
    if (name == "copyErrorText" && call.span.file == program.prelude) {
      checkArgument(call.arguments[0], Type::String);
      noteBorrowed(*call.arguments[0]);
      return useBuiltin(call, Builtin::CopyErrorText, Type::String);
    }
    if (name == "errorPlace" && program.isLibrary(call.span.file)) {
      checkArgument(call.arguments[0], errorType());
      call.isFresh = true;
      return useBuiltin(call, Builtin::ErrorPlace, Type::String);
    }
    if (name == "hashValue" && call.span.file == program.prelude) {
      requireKey(checkExpression(call.arguments[0]), call.span);
      return useBuiltin(call, Builtin::HashValue, Type::Unumber32);
    }
    static const std::map<std::string, Builtin> generatorCalls = {{"resumeGenerator", Builtin::ResumeGenerator},
                                                                  {"closeGenerator", Builtin::CloseGenerator},
                                                                  {"destroyGenerator", Builtin::DestroyGenerator}};
    if (generatorCalls.contains(name) && call.span.file == program.prelude) {
      checkExpression(call.arguments[0]);
      if (name == "resumeGenerator") {
        noteValueCall(call.span);
      }
      return useBuiltin(call, generatorCalls.at(name), Type::Void);
    }
    if (name == "plainKey" && call.span.file == program.prelude) {
      return useBuiltin(call, Builtin::PlainKey, checkExpression(call.arguments[0]));
    }
    if (name == "sameValue" && program.isLibrary(call.span.file)) {
      checkExpression(call.arguments[0]);
      checkExpression(call.arguments[1]);
      return useBuiltin(call, Builtin::SameValue, Type::Boolean);
    }
    if (program.isLibrary(call.span.file) && (name == "taskOf" || name == "addressOf")) {
      checkExpression(call.arguments[0]);
      Builtin builtin = Builtin::AddressOf;
      if (name == "taskOf") {
        builtin = Builtin::TaskOf;
      }
      return useBuiltin(call, builtin, Type::Unumber64);
    }
    if (program.isLibrary(call.span.file) && name == "parkTask") {
      return useBuiltin(call, Builtin::ParkTask, Type::Void);
    }
    if (name == "free") {
      requireCount(call, name, 1, 1);
      if (isPromise(checkExpression(call.arguments[0])) && !program.isLibrary(call.span.file)) {
        throw CompileError(call.span, "'await' frees a promise, so do not free it yourself");
      }
      checkFreeable(*call.arguments[0]);
      return useBuiltin(call, Builtin::Free, Type::Void);
    }
    if ((name == "createArena" || name == "setAllocator") && isOwnFile(call.span.file)) {
      usesAllocator = true;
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
      Type given = call.arguments[0]->type;
      if (given.kind == TypeKind::Pointer && isByte(*given.element)) {
        call.isFresh = true;
        return useBuiltin(call, Builtin::PointerText, Type::String);
      }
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
    if (checkedArguments.erase(member.object.get()) == 0) {
      checkExpression(member.object);
    }
    completeMember(member, member.object->type);
    guardOptional(member.object, member.isOptional);
    shareBase(member.object, member.property);
    Type type = member.object->type;
    if (type.kind == TypeKind::Object) {
      return resolveObjectMethod(call, member);
    }
    if (type.kind == TypeKind::Pointer) {
      return resolvePointerMethod(call, member);
    }
    if (type.isStep) {
      return resolveValueCall(call);
    }
    if (type.kind == TypeKind::Tuple) {
      openTuple(member.object);
      type = member.object->type;
    }
    if (literalBase(type)) {
      decay(member.object);
      type = member.object->type;
    }
    if (isMixed(type)) {
      requirePresent(type, member);
      throw CompileError(member.span, "narrow '" + typeName(type) + "' to one type before calling '" + member.property +
                                          "'");
    }
    if (type.kind == TypeKind::Enum && member.property == "toString") {
      decay(member.object);
      type = member.object->type;
    }
    Type result = Type::Void;
    if (isNumeric(type)) {
      if (std::optional<Type> found = resolveNumberMethod(call, member)) {
        return *found;
      }
    }
    if (type == Type::String) {
      if (std::optional<Type> found = resolvePatternMethod(call, member)) {
        return *found;
      }
      if (std::optional<Type> found = resolveTextMethod(call, member)) {
        return *found;
      }
      result = resolveStringMethod(call, member.property);
    } else if (isSequence(type)) {
      requireElementType(*member.object);
      if (std::optional<Type> found = resolveListMethod(call, member)) {
        return *found;
      }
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

  FunctionStatement &siblingFunction(const FunctionStatement &function, const std::string &name) const {
    return *units[function.span.file]->root.symbols.at(name).function;
  }

  FunctionStatement &libraryFunction(const std::string &global, const std::string &name) const {
    return *units[program.globals.at(global)]->root.symbols.at(name).function;
  }

  Type callLibrary(CallExpression &call, FunctionStatement &function, std::vector<ExpressionPointer> arguments) {
    call.arguments = std::move(arguments);
    call.typeArguments.clear();
    return resolveFunctionCall(call, function);
  }

  FunctionStatement &listFunction(const std::string &name, const std::vector<Type> &types, Span span) {
    return instantiateFunction(libraryFunction("%array", name), types, span);
  }

  static ExpressionPointer packArguments(std::vector<ExpressionPointer> &arguments, size_t from, Span span) {
    std::vector<ExpressionPointer> values(std::make_move_iterator(arguments.begin() + static_cast<ptrdiff_t>(from)),
                                          std::make_move_iterator(arguments.end()));
    arguments.resize(from);
    return std::make_unique<ArrayExpression>(span, std::move(values));
  }

  ExpressionPointer spreadList(ExpressionPointer list) {
    Span span = list->span;
    checkedArguments.insert(list.get());
    std::vector<ExpressionPointer> elements;
    elements.push_back(std::make_unique<SpreadExpression>(span, std::move(list)));
    auto array = std::make_unique<ArrayExpression>(span, std::move(elements));
    array->type = resolveArray(*array, nullptr);
    checkedArguments.insert(array.get());
    return array;
  }

  ExpressionPointer viewList(ExpressionPointer list) {
    Type type = list->type;
    Span span = list->span;
    Type wanted = sequenceOf(TypeKind::Slice, *type.element);
    bool isPlace = list->kind == ExpressionKind::Identifier || list->kind == ExpressionKind::Index || isStoredField(*list);
    if (type.kind == TypeKind::FixedArray && !isPlace) {
      return spreadList(std::move(list));
    }
    if (type.kind == TypeKind::FixedArray) {
      checkedArguments.erase(list.get());
      auto callee = std::make_unique<MemberExpression>(span, std::move(list), "view");
      list = std::make_unique<CallExpression>(span, std::move(callee), std::vector<ExpressionPointer>());
      checkExpression(list);
    } else if (type != wanted) {
      list = std::make_unique<CastExpression>(span, wanted, std::move(list));
    }
    checkedArguments.insert(list.get());
    return list;
  }

  ExpressionPointer copyList(ExpressionPointer list) {
    Type element = *list->type.element;
    Span span = list->span;
    std::vector<ExpressionPointer> arguments;
    arguments.push_back(viewList(std::move(list)));
    auto call = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "slice"),
                                                 std::vector<ExpressionPointer>());
    call->type = callLibrary(*call, listFunction("slice", {element}, span), std::move(arguments));
    checkedArguments.insert(call.get());
    return call;
  }

  Type resolveListCopy(CallExpression &call, ExpressionPointer list) {
    std::vector<ExpressionPointer> elements;
    Type element = *list->type.element;
    Span span = list->span;
    checkedArguments.insert(list.get());
    elements.push_back(std::make_unique<SpreadExpression>(span, std::move(list)));
    for (ExpressionPointer &argument : call.arguments) {
      if (argument->kind != ExpressionKind::Spread) {
        Type given = checkExpression(argument, &element);
        checkedArguments.insert(argument.get());
        if (isSequence(given) && element.kind != given.kind) {
          argument = std::make_unique<SpreadExpression>(argument->span, std::move(argument));
        }
      }
      elements.push_back(std::move(argument));
    }
    std::vector<ExpressionPointer> arguments;
    arguments.push_back(std::make_unique<ArrayExpression>(call.span, std::move(elements)));
    return callLibrary(call, listFunction("joined", {element}, call.span), std::move(arguments));
  }

  std::optional<Type> resolveListMethod(CallExpression &call, MemberExpression &member) {
    if (program.isLibrary(call.span.file) || !program.globals.contains("%array")) {
      return std::nullopt;
    }
    static const std::map<std::string, std::string> readers = {
        {"at", "getAt"},           {"includes", "includes"},   {"indexOf", "indexOf"},
        {"lastIndexOf", "lastIndexOf"}, {"slice", "slice"},    {"toReversed", "toReversed"},
        {"with", "withValue"},
    };
    static const std::map<std::string, std::string> testers = {
        {"find", "find"}, {"findLast", "findLast"}, {"findLastIndex", "findLastIndex"}};
    static const std::set<std::string> growers = {"shift", "pop", "unshift", "splice", "push"};
    static const std::set<std::string> changers = {"reverse", "fill", "copyWithin"};
    std::string name = member.property;
    std::vector<ExpressionPointer> &arguments = call.arguments;
    Type type = member.object->type;
    Type element = *type.element;
    Span span = call.span;
    if (type.isReadonly && (growers.contains(name) || changers.contains(name))) {
      throw CompileError(span, "'" + typeName(type) + "' cannot be changed");
    }
    if (growers.contains(name) && type.kind != TypeKind::Array) {
      throw CompileError(span, "a '" + typeName(type) + "' cannot change its length");
    }
    std::vector<ExpressionPointer> given;
    auto passRest = [&]() {
      given.insert(given.end(), std::make_move_iterator(arguments.begin()), std::make_move_iterator(arguments.end()));
      return std::move(given);
    };
    if (auto reader = readers.find(name); reader != readers.end()) {
      given.push_back(viewList(std::move(member.object)));
      FunctionStatement &function = listFunction(reader->second, {element}, span);
      requireCount(call, name, requiredCount(function) - 1, function.parameters.size() - 1);
      Type result = callLibrary(call, function, passRest());
      if (name == "indexOf" || name == "lastIndexOf") {
        call.naturalRange = IntegerRange{-1, maximumLength};
      }
      return result;
    }
    if (auto tester = testers.find(name); tester != testers.end()) {
      requireCount(call, name, 1, 1);
      given.push_back(viewList(std::move(member.object)));
      return callLibrary(call, libraryFunction("%array", tester->second), passRest());
    }
    if (name == "reduceRight" || (name == "reduce" && arguments.size() == 1)) {
      requireCount(call, name, 1, 2);
      given.push_back(viewList(std::move(member.object)));
      if (arguments.size() == 2) {
        FunctionStatement *function = &libraryFunction("%array", "reduceRight");
        if (arguments[1]->kind == ExpressionKind::String && arguments[0]->kind == ExpressionKind::Function) {
          function = &libraryFunction("%array", "reduceTexts");
        }
        Type result = callLibrary(call, *function, passRest());
        if (call.function->freesTotals && returnsOwned(*arguments[1], 0)) {
          call.isFresh = true;
          arguments.push_back(std::make_unique<BooleanExpression>(span, true));
          checkExpression(arguments.back());
          call.provided = arguments.size();
        }
        return result;
      }
      std::string target = "reduceFirst";
      if (name == "reduceRight") {
        target = "reduceLast";
      }
      return callLibrary(call, listFunction(target, {element}, span), passRest());
    }
    if (changers.contains(name)) {
      if (type.kind == TypeKind::FixedArray) {
        throw CompileError(span, "change a FixedArray through a view, such as list.view()." + name + "(...)");
      }
      checkedArguments.insert(member.object.get());
      given.push_back(std::move(member.object));
      FunctionStatement &function = listFunction(name, {type, element}, span);
      requireCount(call, name, requiredCount(function) - 1, function.parameters.size() - 1);
      return callLibrary(call, function, passRest());
    }
    if ((name == "shift" || name == "pop") && element.kind != TypeKind::FixedArray) {
      requireCount(call, name, 0, 0);
      std::string target = "removeFirst";
      if (name == "pop") {
        target = "removeLast";
      }
      checkedArguments.insert(member.object.get());
      given.push_back(std::move(member.object));
      return callLibrary(call, listFunction(target, {element}, span), std::move(given));
    }
    bool hasSpread = std::any_of(arguments.begin(), arguments.end(), [](const ExpressionPointer &argument) {
      return argument->kind == ExpressionKind::Spread;
    });
    if (name == "unshift" || (name == "push" && (hasSpread || arguments.empty()))) {
      std::string target = "addAll";
      if (name == "unshift") {
        target = "addFirst";
      }
      checkedArguments.insert(member.object.get());
      ExpressionPointer values = packArguments(arguments, 0, span);
      given.push_back(std::move(member.object));
      given.push_back(std::move(values));
      return callLibrary(call, listFunction(target, {element}, span), std::move(given));
    }
    if (name == "splice" || name == "toSpliced") {
      std::string target = "replacePart";
      if (name == "toSpliced") {
        target = "withPart";
        given.push_back(viewList(std::move(member.object)));
      } else {
        checkedArguments.insert(member.object.get());
        given.push_back(std::move(member.object));
      }
      if (arguments.empty()) {
        arguments.push_back(std::make_unique<NumberExpression>(span, constantFromDouble(0)));
        arguments.push_back(std::make_unique<NumberExpression>(span, constantFromDouble(0)));
      }
      if (arguments.size() == 1) {
        arguments.push_back(std::make_unique<IdentifierExpression>(span, "Infinity"));
      }
      ExpressionPointer values = packArguments(arguments, 2, span);
      arguments.push_back(std::move(values));
      return callLibrary(call, listFunction(target, {element}, span), passRest());
    }
    if (name == "join" && !isText(element) && !isEmptyArray(type)) {
      requireCount(call, name, 0, 1);
      checkedArguments.insert(member.object.get());
      given.push_back(std::move(member.object));
      if (arguments.empty()) {
        given.push_back(std::make_unique<StringExpression>(call.span, ","));
      } else {
        given.push_back(std::move(arguments[0]));
      }
      if (type.kind == TypeKind::FixedArray) {
        given[0] = spreadList(std::move(given[0]));
        type = given[0]->type;
      }
      FunctionStatement &function = joinShape(type, call.span);
      return callLibrary(call, function, std::move(given));
    }
    if (name == "concat") {
      return resolveListCopy(call, std::move(member.object));
    }
    if (name == "toSorted") {
      requireCount(call, name, 0, 1);
      member.object = copyList(std::move(member.object));
      checkedArguments.erase(member.object.get());
      member.property = "sort";
      if (arguments.empty() && element != Type::String) {
        checkedArguments.insert(member.object.get());
      }
      return resolveListMethod(call, member);
    }
    if (name == "flatMap") {
      requireCount(call, name, 1, 1);
      checkedArguments.insert(member.object.get());
      auto callee = std::make_unique<MemberExpression>(span, std::move(member.object), "map");
      member.object = std::make_unique<CallExpression>(span, std::move(callee), std::move(arguments));
      arguments.clear();
      checkExpression(member.object);
      member.property = "flat";
      type = member.object->type;
      element = *type.element;
      name = "flat";
      if (!isSequence(element) && !isMixed(element)) {
        ExpressionPointer mapped = std::move(member.object);
        checkedArguments.insert(mapped.get());
        given.push_back(std::move(mapped));
        return callLibrary(call, listFunction("joined", {element}, span), std::move(given));
      }
    }
    if (name == "flat") {
      requireCount(call, name, 0, 1);
      double depth = 1;
      if (!arguments.empty()) {
        checkExpression(arguments[0]);
        if (!arguments[0]->constant) {
          throw CompileError(arguments[0]->span, "the depth of 'flat' must be written as a number, because it decides the type");
        }
        depth = arguments[0]->constant->value;
        arguments.clear();
      }
      return flattenList(call, std::move(member.object), depth);
    }
    if (name == "entries" || name == "values" || name == "keys") {
      requireCount(call, name, 0, 0);
      ExpressionPointer list = std::move(member.object);
      if (type.kind != TypeKind::Array || type.isReadonly) {
        list = copyList(std::move(list));
      }
      bool isOwner = ownsArray(withoutCasts(*list));
      checkedArguments.insert(list.get());
      given.push_back(std::move(list));
      given.push_back(std::make_unique<BooleanExpression>(span, isOwner));
      return callLibrary(call, listFunction(name + "Of", {element}, span), std::move(given));
    }
    return std::nullopt;
  }

  static size_t requiredCount(const FunctionStatement &function) {
    size_t count = 0;
    while (count < function.parameters.size() && !function.parameters[count].defaultValue &&
           !function.parameters[count].isRest) {
      count++;
    }
    return count;
  }

  Type flattenList(CallExpression &call, ExpressionPointer list, double depth) {
    Span span = call.span;
    while (depth >= 1) {
      Type element = *list->type.element;
      std::vector<Type> types;
      bool hasList = false;
      for (Type member : alternativesOf(element)) {
        if (isSequence(member)) {
          hasList = true;
          types.push_back(*member.element);
        } else {
          types.push_back(member);
        }
      }
      if (!hasList) {
        break;
      }
      std::string name = "flat";
      std::vector<Type> chosen = {element, unionOf(types)};
      if (element.kind == TypeKind::Union) {
        name = "flatMixed";
      }
      std::vector<ExpressionPointer> given;
      given.push_back(viewList(std::move(list)));
      auto flat = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, name),
                                                   std::vector<ExpressionPointer>());
      flat->type = callLibrary(*flat, listFunction(name, chosen, span), std::move(given));
      list = std::move(flat);
      depth -= 1;
    }
    Type element = *list->type.element;
    std::vector<ExpressionPointer> given;
    checkedArguments.insert(list.get());
    given.push_back(std::move(list));
    return callLibrary(call, listFunction("joined", {element}, span), std::move(given));
  }

  std::optional<Type> resolveTextMethod(CallExpression &call, MemberExpression &member) {
    if (program.isLibrary(call.span.file) || !program.globals.contains("%text")) {
      return std::nullopt;
    }
    static const std::set<std::string> methods = {
        "charAt",      "at",          "codePointAt", "substring",   "substr",     "trimStart",
        "trimEnd",     "lastIndexOf", "repeat",      "padStart",    "padEnd",     "toUpperCase",
        "toLowerCase", "concat",      "normalize",   "toLocaleUpperCase", "toLocaleLowerCase",
        "localeCompare", "isWellFormed", "toWellFormed"};
    static const std::set<std::string> placed = {"includes", "startsWith", "endsWith"};
    std::string name = member.property;
    if (name == "split" && call.arguments.size() == 2) {
      name = "splitSome";
    } else if (!methods.contains(name) && !(placed.contains(name) && call.arguments.size() == 2)) {
      return std::nullopt;
    }
    std::vector<ExpressionPointer> given;
    checkedArguments.insert(member.object.get());
    given.push_back(std::move(member.object));
    given.insert(given.end(), std::make_move_iterator(call.arguments.begin()),
                 std::make_move_iterator(call.arguments.end()));
    Type result = callLibrary(call, libraryFunction("%text", name), std::move(given));
    if (name == "lastIndexOf") {
      call.naturalRange = IntegerRange{-1, maximumLength};
    }
    return result;
  }

  std::optional<Type> resolveNumberMethod(CallExpression &call, MemberExpression &member) {
    static const std::set<std::string> methods = {"toFixed", "toPrecision", "toExponential"};
    std::string name = member.property;
    if (name == "toLocaleString") {
      throw CompileError(member.span, "'toLocaleString' on a number is not supported yet, use 'toFixed' or 'toString'");
    }
    if (name == "toString" && call.arguments.size() == 1) {
      name = "toRadix";
    } else if (!methods.contains(name)) {
      return std::nullopt;
    }
    if (!program.globals.contains("%text")) {
      return std::nullopt;
    }
    std::vector<ExpressionPointer> given;
    checkedArguments.insert(member.object.get());
    given.push_back(std::move(member.object));
    given.insert(given.end(), std::make_move_iterator(call.arguments.begin()),
                 std::make_move_iterator(call.arguments.end()));
    return callLibrary(call, libraryFunction("%text", name), std::move(given));
  }

  static std::string builtInOwner(const Expression &object) {
    if (object.kind != ExpressionKind::Identifier) {
      return "";
    }
    return static_cast<const IdentifierExpression &>(object).name;
  }

  static bool isFilledArray(const CallExpression &call) {
    if (call.callee->kind != ExpressionKind::Member || call.arguments.size() != 1) {
      return false;
    }
    const auto &member = static_cast<const MemberExpression &>(*call.callee);
    if (member.property != "fill" || member.object->kind != ExpressionKind::New) {
      return false;
    }
    const auto &created = static_cast<const NewExpression &>(*member.object);
    return created.typeNode.name == "Array" && created.arguments.size() == 1;
  }

  Type resolveFilledArray(CallExpression &call) {
    auto &member = static_cast<MemberExpression &>(*call.callee);
    auto &created = static_cast<NewExpression &>(*member.object);
    FunctionStatement *function = &libraryFunction("%array", "filled");
    std::vector<ExpressionPointer> arguments;
    if (!created.typeNode.arguments.empty()) {
      function = &instantiateFunction(*function, {resolveElement(created.typeNode.arguments[0])}, call.span);
    }
    arguments.push_back(std::move(created.arguments[0]));
    arguments.push_back(std::move(call.arguments[0]));
    return callLibrary(call, *function, std::move(arguments));
  }

  std::optional<Type> resolveStaticCall(ExpressionPointer &expression) {
    auto &call = static_cast<CallExpression &>(*expression);
    if (std::optional<Type> found = resolveObjectCall(call)) {
      return found;
    }
    if (program.globals.contains("%array") && !program.isLibrary(call.span.file) && isFilledArray(call)) {
      return resolveFilledArray(call);
    }
    if (call.callee->kind != ExpressionKind::Member) {
      return std::nullopt;
    }
    const auto &member = static_cast<const MemberExpression &>(*call.callee);
    std::string owner = builtInOwner(*member.object);
    if ((owner != "String" && owner != "Number" && owner != "Array") || lookup(owner) != nullptr) {
      return std::nullopt;
    }
    static const std::set<std::string> numbers = {"isNaN",         "isFinite", "isInteger",
                                                  "isSafeInteger", "parseInt", "parseFloat"};
    static const std::set<std::string> texts = {"fromCharCode", "fromCodePoint"};
    Span span = call.span;
    if ((owner == "Number" && numbers.contains(member.property)) ||
        (owner == "String" && texts.contains(member.property))) {
      return resolveFunctionCall(call, libraryFunction("%text", member.property));
    }
    if (owner != "Array") {
      throw CompileError(member.span, "'" + owner + "." + member.property + "' does not exist");
    }
    if (member.property == "of") {
      std::vector<ExpressionPointer> elements = std::move(call.arguments);
      expression = std::make_unique<ArrayExpression>(span, std::move(elements));
      return resolveArray(static_cast<ArrayExpression &>(*expression), nullptr);
    }
    if (member.property != "from") {
      return std::nullopt;
    }
    requireCount(call, "Array.from", 1, 2);
    ExpressionPointer source = std::move(call.arguments[0]);
    bool isCounted = source->kind == ExpressionKind::Object;
    ExpressionPointer list;
    if (isCounted) {
      auto &object = static_cast<ObjectExpression &>(*source);
      if (object.entries.size() != 1 || object.entries[0].name != "length") {
        throw CompileError(source->span, "'Array.from' needs an array, something iterable, or { length: count }");
      }
      std::vector<ExpressionPointer> given;
      given.push_back(std::move(object.entries[0].value));
      auto empty = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "emptyList"),
                                                    std::vector<ExpressionPointer>());
      empty->type = callLibrary(*empty, libraryFunction("%array", "emptyList"), std::move(given));
      checkedArguments.insert(empty.get());
      list = std::move(empty);
    } else {
      std::vector<ExpressionPointer> elements;
      elements.push_back(std::make_unique<SpreadExpression>(source->span, std::move(source)));
      list = std::make_unique<ArrayExpression>(span, std::move(elements));
      list->type = resolveArray(static_cast<ArrayExpression &>(*list), nullptr);
      checkedArguments.insert(list.get());
    }
    if (call.arguments.size() == 1) {
      checkedArguments.erase(list.get());
      expression = std::move(list);
      return expression->type;
    }
    std::vector<ExpressionPointer> arguments;
    arguments.push_back(std::move(call.arguments[1]));
    auto callee = std::make_unique<MemberExpression>(span, std::move(list), "map");
    expression = std::make_unique<CallExpression>(span, std::move(callee), std::move(arguments));
    return resolveMethod(static_cast<CallExpression &>(*expression));
  }

  std::optional<Type> resolvePatternMethod(CallExpression &call, MemberExpression &member) {
    static const std::map<std::string, std::string> targets = {
        {"match", "matchFirst"},     {"matchAll", "matchAll"},      {"search", "search"},
        {"replace", "replaceText"},  {"replaceAll", "replaceEvery"}, {"split", "splitPattern"},
    };
    const std::string &name = member.property;
    auto target = targets.find(name);
    if (target == targets.end() || call.arguments.empty()) {
      return std::nullopt;
    }
    std::vector<ExpressionPointer> &arguments = call.arguments;
    if (arguments[0]->kind == ExpressionKind::Spread) {
      return std::nullopt;
    }
    checkExpression(arguments[0]);
    bool isPattern = isLibraryClass(arguments[0]->type, "RegExp");
    checkedArguments.insert(arguments[0].get());
    std::string chosen = target->second;
    if (!isPattern) {
      if (name == "match" || name == "matchAll" || name == "search") {
        throw CompileError(arguments[0]->span, "'" + name + "' needs a regular expression, such as /a+/");
      }
      if (name != "replaceAll") {
        return std::nullopt;
      }
      chosen = "replaceAllText";
    }
    size_t count = 1;
    if (name == "replace" || name == "replaceAll") {
      count = 2;
    }
    requireCount(call, name, count, count);
    if (count == 2 && isPattern) {
      Type parameter = Type::String;
      if (arguments[1]->kind != ExpressionKind::Function) {
        parameter = checkExpression(arguments[1]);
        checkedArguments.insert(arguments[1].get());
      }
      if (arguments[1]->kind == ExpressionKind::Function || parameter.kind == TypeKind::Function) {
        chosen = "replaceWith";
      }
    }
    if (name == "match" && arguments[0]->kind == ExpressionKind::New) {
      const auto &created = static_cast<const NewExpression &>(*arguments[0]);
      if (created.isCached && static_cast<const StringExpression &>(*created.arguments[1]).value.find('g') != std::string::npos) {
        chosen = "matchText";
      }
    }
    checkedArguments.insert(member.object.get());
    arguments.insert(arguments.begin(), std::move(member.object));
    return resolveFunctionCall(call, libraryFunction("RegExp", chosen));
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
      checkPosition(arguments[0], "an index", false);
      call.naturalRange = IntegerRange{0, 65535};
      if (program.isLibrary(call.span.file)) {
        call.naturalRange = IntegerRange{0, 255};
      }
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
    if (name != "view" && name != "sort") {
      noteRead(*member.object);
    }
    bool isGrowable = type.kind == TypeKind::Array;
    if (type.isReadonly && (name == "push" || name == "pop" || name == "sort")) {
      throw CompileError(call.span, "'" + typeName(type) + "' cannot be changed");
    }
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

  std::string tableRow(Type type, const std::string &value, std::vector<std::string> &head, Span span) {
    std::string body;
    auto addCell = [&](const std::string &name, Type held, const std::string &cell) {
      if (std::find(head.begin(), head.end(), name) == head.end()) {
        head.push_back(name);
      }
      int nested = 0;
      if (held.kind == TypeKind::Object) {
        for (const Member &member : declaredMembers(*held.shape)) {
          nested += static_cast<int>(member.kind == MemberKind::Field);
        }
      }
      std::string level = "2";
      if (nested > 2) {
        level = "3";
      }
      body += "cells.push(" + printedValue(held, cell, level, span) + ");\n";
    };
    if (isSequence(type)) {
      body = "for (let at = 0; at < " + value + ".length; at++) {\nif (head.length <= at + 1) {\nhead.push(`${at}`);\n}\ncells.push(" +
             printedValue(*type.element, value + "[at]", "2", span) + ");\n}\n";
    } else if (type.kind == TypeKind::Tuple) {
      const std::vector<Type> &members = type.alternatives->members;
      for (size_t index = 0; index < members.size(); index++) {
        addCell(std::to_string(index), members[index], value + "[" + std::to_string(index) + "]");
      }
    } else if (type.kind == TypeKind::Object && !isBuiltInClass(type)) {
      size_t field = 0;
      for (const Member &member : orderFields(declaredMembers(*type.shape))) {
        if (member.kind != MemberKind::Field) {
          continue;
        }
        std::string name = "field" + std::to_string(field);
        field++;
        body += "const " + name + " = " + value + "[" + writtenText(member.name) + "];\n";
        addCell(member.name, member.type, name);
      }
    } else {
      addCell("Values", type, value);
    }
    return body;
  }

  void drawTable(CallExpression &call) {
    requireCount(call, "console.table", 1, 1);
    Span span = call.span;
    Type type = checkExpression(call.arguments[0]);
    checkedArguments.insert(call.arguments[0].get());
    std::optional<Type> held = recordValue(type);
    if (!held && !isSequence(type)) {
      return;
    }
    std::string shape = shapeTypeName(type);
    std::vector<std::string> head = {"(index)"};
    std::string row;
    std::string loop;
    if (held) {
      row = tableRow(*held, "held", head, span);
      loop = "const pairs = value.pairs();\ndefer free(pairs);\nfor (const [name, held] of pairs) {\nconst cells: string[] = [`${name}`];\n";
    } else {
      row = tableRow(*type.element, "held", head, span);
      loop = "for (let index = 0; index < value.length; index++) {\nconst held = value[index];\nconst cells: string[] = [`${index}`];\n";
    }
    std::string names;
    for (const std::string &name : head) {
      names += writtenText(name) + ", ";
    }
    FunctionStatement &function = shapeFunction("table" + shape.substr(1), [&]() {
      return "(value: " + shape + "): string {\nconst printer = new Printer();\ndefer free(printer);\nconst rows: string[][] = [];\n" +
             "const head: string[] = [" + names + "];\n" + loop + row + "rows.push(cells);\n}\n" +
             "const first = " + std::to_string(head.size()) + ";\ndefer freeNames(head, first);\nreturn drawTable(head, rows);\n}\n";
    });
    std::vector<ExpressionPointer> arguments;
    arguments.push_back(std::move(call.arguments[0]));
    auto text = std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "String"),
                                                 std::vector<ExpressionPointer>());
    text->type = callLibrary(*text, function, std::move(arguments));
    checkedArguments.insert(text.get());
    call.arguments[0] = std::move(text);
  }

  Type resolveConsoleLog(CallExpression &call) {
    expandFormat(call);
    const std::string &method = static_cast<const MemberExpression &>(*call.callee).property;
    call.callKind = CallKind::ConsoleLog;
    call.isError = method == "warn" || method == "error";
    for (ExpressionPointer &argument : call.arguments) {
      if (!checkedArguments.contains(argument.get()) && checkExpression(argument) == Type::Void) {
        throw CompileError(argument->span, "printing a void value is not supported yet");
      }
      noteRead(*argument);
      decay(argument);
      makeText(argument, true);
      if (!isText(argument->type) && !isPrintable(argument->type)) {
        std::string message = "printing '" + typeName(argument->type) + "' is not supported yet";
        if (isSequence(argument->type)) {
          message += ", use join(...)";
        }
        throw CompileError(argument->span, message);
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

  const char *testSibling(CallExpression &call, const std::string &name) {
    size_t position = call.arguments.size() - 1;
    if (call.arguments.empty() || (name != "test" && name != "expect")) {
      return nullptr;
    }
    ExpressionPointer &argument = call.arguments[position];
    bool isAsync = false;
    if (argument->kind == ExpressionKind::Function) {
      isAsync = static_cast<const FunctionExpression &>(*argument).function->isAsync;
    } else {
      Type given = checkExpression(argument);
      checkedArguments.insert(argument.get());
      if (given.kind != TypeKind::Function) {
        return nullptr;
      }
      isAsync = isPromise(given.signature->result);
    }
    if (name == "expect") {
      return "expectCall";
    }
    if (isAsync) {
      return "testAsync";
    }
    return nullptr;
  }

  Type resolveFunctionCall(CallExpression &call, FunctionStatement &declared) {
    if (isEarly) {
      prepareFunction(declared);
    }
    if (declared.isForeign) {
      return resolveForeignCall(call, declared);
    }
    if (program.isLibrary(declared.span.file) && declared.name == "spawn" && declared.generic && !call.arguments.empty() &&
        !program.isLibrary(call.span.file)) {
      Type given = checkExpression(call.arguments[0]);
      checkedArguments.insert(call.arguments[0].get());
      if (given.kind == TypeKind::Function && given.signature->result == Type::Void) {
        return resolveFunctionCall(call, siblingFunction(declared, "spawnPlain"));
      }
      if (given.kind == TypeKind::Function && isPromise(given.signature->result)) {
        return resolveFunctionCall(call, siblingFunction(declared, "spawnAsync"));
      }
    }
    if (program.isLibrary(declared.span.file) && !program.isLibrary(call.span.file)) {
      if (const char *sibling = testSibling(call, declared.name)) {
        return resolveFunctionCall(call, siblingFunction(declared, sibling));
      }
    }
    FunctionStatement &function = chooseFunction(call, declared);
    call.callKind = CallKind::Function;
    call.function = &function;
    call.provided = checkArguments(call.arguments, function, function.name, call.span);
    call.overload = chosenOverload;
    call.isFresh = call.isFresh || function.isGenerator || isLibraryResult(function);
    noteThrow(function, call.span);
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

bool check(Program &program, const std::vector<SourceFile> &sources) {
  Checker(program, sources).run();
  return program.errors.empty();
}

}
