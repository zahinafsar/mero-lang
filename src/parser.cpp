#include "parser.hpp"

#include "lexer.hpp"

#include <algorithm>
#include <iterator>
#include <unordered_map>
#include <unordered_set>

namespace trust {

namespace {

const std::unordered_map<std::string, BinaryOperator> binaryOperators = {
    {"+", BinaryOperator::Add},
    {"-", BinaryOperator::Subtract},
    {"*", BinaryOperator::Multiply},
    {"/", BinaryOperator::Divide},
    {"%", BinaryOperator::Remainder},
    {"**", BinaryOperator::Power},
    {"&", BinaryOperator::BitAnd},
    {"|", BinaryOperator::BitOr},
    {"^", BinaryOperator::BitXor},
    {"<<", BinaryOperator::ShiftLeft},
    {">>", BinaryOperator::ShiftRight},
    {">>>", BinaryOperator::ShiftRightUnsigned},
    {"==", BinaryOperator::Equal},
    {"===", BinaryOperator::Equal},
    {"!=", BinaryOperator::NotEqual},
    {"!==", BinaryOperator::NotEqual},
    {"<", BinaryOperator::Less},
    {"<=", BinaryOperator::LessEqual},
    {">", BinaryOperator::Greater},
    {">=", BinaryOperator::GreaterEqual},
};

const std::unordered_map<std::string, int> precedences = {
    {"||", 1}, {"&&", 2}, {"|", 3},  {"^", 4},   {"&", 5},   {"==", 6},  {"!=", 6},
    {"===", 6}, {"!==", 6}, {"<", 7}, {"<=", 7}, {">", 7},   {">=", 7},  {"<<", 8},
    {">>", 8}, {">>>", 8}, {"+", 9}, {"-", 9},   {"*", 10},  {"/", 10},  {"%", 10},
    {"**", 11},
};

const std::unordered_set<std::string> compoundAssignments = {
    "+=", "-=", "*=", "/=", "%=", "**=", "&=", "|=", "^=", "<<=", ">>=", ">>>=",
};

const std::unordered_set<std::string> declarationWords = {
    "namespace", "module", "declare", "async", "errdefer",
};

const std::unordered_set<std::string> modifiers = {
    "public", "private", "protected", "static", "readonly", "abstract", "override",
};

struct Pattern;

struct PatternEntry {
  Span span;
  std::string property;
  std::string name;
  std::unique_ptr<Pattern> nested;
  bool isRest = false;
  bool isHole = false;
};

struct Pattern {
  bool isObject = false;
  Span span;
  std::vector<PatternEntry> entries;
};

struct Modifiers {
  Access access = Access::Public;
  bool hasAccess = false;
  bool isStatic = false;
  bool isReadonly = false;
  bool isAbstract = false;
};

class Parser {
public:
  explicit Parser(std::vector<Token> tokens) : tokens(std::move(tokens)) {}

  Program run() {
    Program program;
    while (current().kind != TokenKind::End) {
      program.statements.push_back(parseStatement());
    }
    return program;
  }

private:
  std::vector<Token> tokens;
  size_t index = 0;
  size_t temporaries = 0;

  const Token &current() const {
    return tokens[index];
  }

  const Token &following() const {
    if (index + 1 < tokens.size()) {
      return tokens[index + 1];
    }
    return tokens.back();
  }

  Token take() {
    Token token = tokens[index];
    if (token.kind != TokenKind::End) {
      index++;
    }
    return token;
  }

  static std::string describe(const Token &token) {
    if (token.kind == TokenKind::End) {
      return "the end of the file";
    }
    if (token.kind == TokenKind::String) {
      return "a string";
    }
    if (token.kind == TokenKind::Template) {
      return "a template string";
    }
    return "'" + token.text + "'";
  }

  [[noreturn]] void fail(const std::string &message) const {
    throw CompileError(current().span, message);
  }

  bool isPunctuator(const std::string &text) const {
    return current().kind == TokenKind::Punctuator && current().text == text;
  }

  bool isKeyword(const std::string &text) const {
    return current().kind == TokenKind::Keyword && current().text == text;
  }

  bool acceptPunctuator(const std::string &text) {
    if (!isPunctuator(text)) {
      return false;
    }
    index++;
    return true;
  }

  bool acceptKeyword(const std::string &text) {
    if (!isKeyword(text)) {
      return false;
    }
    index++;
    return true;
  }

  Token expectPunctuator(const std::string &text) {
    if (!isPunctuator(text)) {
      fail("expected '" + text + "' but found " + describe(current()));
    }
    return take();
  }

  Token expectIdentifier(const std::string &purpose) {
    if (current().kind != TokenKind::Identifier) {
      fail("expected " + purpose + " but found " + describe(current()));
    }
    return take();
  }

  void endStatement() {
    if (acceptPunctuator(";")) {
      return;
    }
    if (isPunctuator("}") || current().kind == TokenKind::End || current().newlineBefore) {
      return;
    }
    fail("expected ';' but found " + describe(current()));
  }

  void closeTypeArguments() {
    if (current().kind == TokenKind::Punctuator && current().text.size() > 1 && current().text[0] == '>') {
      Token &token = tokens[index];
      token.text.erase(0, 1);
      token.span.offset++;
      token.span.column++;
      return;
    }
    expectPunctuator(">");
  }

  TypeNode parseTypeArgument() {
    if (current().kind != TokenKind::Number) {
      return parseType();
    }
    Token token = take();
    if (!token.number.isInteger || token.number.integer > maximumLength) {
      throw CompileError(token.span, "a length must be a whole number up to " + std::to_string(maximumLength));
    }
    TypeNode node;
    node.kind = TypeNodeKind::Length;
    node.span = token.span;
    node.length = static_cast<uint64_t>(token.number.integer);
    return node;
  }

  size_t findClosing(size_t start) const {
    int depth = 0;
    for (size_t position = start; position < tokens.size(); position++) {
      if (tokens[position].kind != TokenKind::Punctuator) {
        continue;
      }
      const std::string &text = tokens[position].text;
      if (text == "(" || text == "[" || text == "{") {
        depth++;
      } else if (text == ")" || text == "]" || text == "}") {
        depth--;
        if (depth == 0) {
          return position;
        }
      }
    }
    return tokens.size() - 1;
  }

  bool isPunctuatorAt(size_t position, const std::string &text) const {
    return position < tokens.size() && tokens[position].kind == TokenKind::Punctuator && tokens[position].text == text;
  }

  Token expectMemberName() {
    if (isPunctuator("[")) {
      fail("computed property names are not supported yet");
    }
    TokenKind kind = current().kind;
    if (kind != TokenKind::Identifier && kind != TokenKind::Keyword && kind != TokenKind::String) {
      fail("expected a property name but found " + describe(current()));
    }
    return take();
  }

  void endMember() {
    if (acceptPunctuator(",")) {
      return;
    }
    endStatement();
  }

  TypeNode parseFunctionType() {
    TypeNode node;
    node.kind = TypeNodeKind::Function;
    node.span = expectPunctuator("(").span;
    while (!isPunctuator(")")) {
      if (isPunctuator("...")) {
        fail("rest parameters are not supported in function types yet");
      }
      expectIdentifier("a parameter name");
      if (isPunctuator("?")) {
        fail("optional parameters are not supported yet");
      }
      expectPunctuator(":");
      node.arguments.push_back(parseType());
      if (!acceptPunctuator(",")) {
        break;
      }
    }
    expectPunctuator(")");
    return node;
  }

  TypeNode parseObjectType() {
    TypeNode node;
    node.kind = TypeNodeKind::Object;
    node.span = expectPunctuator("{").span;
    while (!isPunctuator("}")) {
      if (current().kind == TokenKind::End) {
        throw CompileError(node.span, "this '{' is never closed");
      }
      if (isPunctuator("[") || isPunctuator("(") || isPunctuator("<") || isKeyword("new")) {
        fail("this kind of type is not supported yet");
      }
      TypeMember member;
      if (current().kind == TokenKind::Identifier && current().text == "readonly" &&
          following().kind != TokenKind::Punctuator) {
        take();
        member.isReadonly = true;
      }
      Token name = expectMemberName();
      member.span = name.span;
      member.name = name.text;
      if (isPunctuator("?")) {
        fail("optional properties are not supported yet");
      }
      if (isPunctuator("<")) {
        fail("generics are not supported yet");
      }
      if (isPunctuator("(")) {
        member.isMethod = true;
        member.type = parseFunctionType();
        if (!acceptPunctuator(":")) {
          throw CompileError(name.span, "method '" + name.text + "' needs a return type");
        }
        member.type.arguments.push_back(parseType());
      } else {
        if (!acceptPunctuator(":")) {
          throw CompileError(name.span, "property '" + name.text + "' needs a type");
        }
        member.type = parseType();
      }
      node.members.push_back(std::move(member));
      endMember();
    }
    take();
    return node;
  }

  TypeNode parseTypeName() {
    if (current().kind != TokenKind::Identifier && !isKeyword("void")) {
      fail("this kind of type is not supported yet");
    }
    Token token = take();
    TypeNode node;
    node.span = token.span;
    node.name = token.text;
    if (acceptPunctuator("<")) {
      do {
        node.arguments.push_back(parseTypeArgument());
      } while (acceptPunctuator(","));
      closeTypeArguments();
    }
    return node;
  }

  bool startsFunctionType() {
    if (!isPunctuatorAt(findClosing(index) + 1, "=>")) {
      return false;
    }
    if (isPunctuatorAt(index + 1, ")") || isPunctuatorAt(index + 1, "...")) {
      return true;
    }
    return isPunctuatorAt(index + 2, ":") || isPunctuatorAt(index + 2, "?") || isPunctuatorAt(index + 2, ",");
  }

  TypeNode parseType() {
    TypeNode node;
    if (isPunctuator("(")) {
      if (startsFunctionType()) {
        node = parseFunctionType();
        expectPunctuator("=>");
        node.arguments.push_back(parseType());
        return node;
      }
      take();
      node = parseType();
      expectPunctuator(")");
    } else if (isPunctuator("{")) {
      node = parseObjectType();
    } else {
      node = parseTypeName();
    }
    while (isPunctuator("[") && !current().newlineBefore && following().kind == TokenKind::Punctuator &&
           following().text == "]") {
      take();
      take();
      TypeNode array;
      array.span = node.span;
      array.name = "Array";
      array.arguments.push_back(std::move(node));
      node = std::move(array);
    }
    if (isPunctuator("[") || isPunctuator("|") || isPunctuator("&") || isPunctuator(".")) {
      fail("this kind of type is not supported yet");
    }
    return node;
  }

  StatementPointer parseStatement() {
    const Token &token = current();
    if (token.kind == TokenKind::Punctuator) {
      if (token.text == "{") {
        return parseBlock();
      }
      if (token.text == ";") {
        return std::make_unique<Statement>(StatementKind::Empty, take().span);
      }
      if (token.text == "@") {
        fail("decorators are not supported yet");
      }
    }
    if (token.kind == TokenKind::Keyword) {
      return parseKeywordStatement();
    }
    if (token.kind == TokenKind::Identifier) {
      bool startsDeclaration = !following().newlineBefore && (following().kind == TokenKind::Identifier ||
                                                             following().kind == TokenKind::Keyword);
      if (isDefer()) {
        return parseDefer();
      }
      if (isUsing()) {
        StatementPointer statement = parseVariables();
        endStatement();
        return statement;
      }
      bool startsClass = token.text == "abstract" && following().kind == TokenKind::Keyword && following().text == "class";
      if (startsClass) {
        return parseClass();
      }
      if (startsDeclaration && following().kind == TokenKind::Identifier &&
          (token.text == "type" || token.text == "interface")) {
        return parseTypeDeclaration();
      }
      if (declarationWords.contains(token.text) && startsDeclaration && following().text != "in" &&
          following().text != "instanceof") {
        fail("'" + token.text + "' is not supported yet");
      }
      if (following().kind == TokenKind::Punctuator && following().text == ":") {
        auto statement = std::make_unique<LabelStatement>(token.span);
        statement->name = take().text;
        take();
        statement->body = parseBody();
        return statement;
      }
    }
    return parseExpressionStatement();
  }

  StatementPointer parseKeywordStatement() {
    const Token &token = current();
    if (token.text == "const" && following().kind == TokenKind::Keyword && following().text == "enum") {
      take();
      return parseEnum();
    }
    if (token.text == "enum") {
      return parseEnum();
    }
    if (token.text == "class") {
      return parseClass();
    }
    if (token.text == "switch") {
      return parseSwitch();
    }
    if (token.text == "let" || token.text == "const" || token.text == "var") {
      StatementPointer statement = parseVariables();
      endStatement();
      return statement;
    }
    if (token.text == "function") {
      return parseFunction();
    }
    if (token.text == "if") {
      return parseIf();
    }
    if (token.text == "while") {
      return parseWhile();
    }
    if (token.text == "do") {
      return parseDoWhile();
    }
    if (token.text == "for") {
      return parseFor();
    }
    if (token.text == "return") {
      return parseReturn();
    }
    if (token.text == "break" || token.text == "continue") {
      return parseJump();
    }
    if (token.text == "else") {
      fail("this 'else' has no matching 'if'");
    }
    if (token.text == "true" || token.text == "false" || token.text == "this" || token.text == "super" ||
        token.text == "new") {
      return parseExpressionStatement();
    }
    fail("'" + token.text + "' is not supported yet");
  }

  StatementPointer parseExpressionStatement() {
    Span span = current().span;
    ExpressionPointer expression = parseExpression();
    endStatement();
    if (expression->kind == ExpressionKind::Assign) {
      auto &assign = static_cast<AssignExpression &>(*expression);
      if (isPatternTarget(*assign.target)) {
        auto block = std::make_unique<BlockStatement>(span);
        assignPattern(std::move(assign.target), std::move(assign.value), block->statements);
        return block;
      }
    }
    return std::make_unique<ExpressionStatement>(span, std::move(expression));
  }

  static bool isPatternTarget(const Expression &target) {
    return target.kind == ExpressionKind::Array || target.kind == ExpressionKind::Object;
  }

  static bool isLiteral(const Expression &expression) {
    return expression.kind == ExpressionKind::Number || expression.kind == ExpressionKind::String ||
           expression.kind == ExpressionKind::Boolean;
  }

  std::string temporaryName() {
    temporaries++;
    return "%" + std::to_string(temporaries);
  }

  static ExpressionPointer refer(Span span, const std::string &name) {
    return std::make_unique<IdentifierExpression>(span, name);
  }

  static ExpressionPointer numberOf(Span span, size_t value) {
    return std::make_unique<NumberExpression>(span, constantFromDouble(static_cast<double>(value)));
  }

  static bool isPlainList(const Expression &expression, size_t count) {
    if (expression.kind != ExpressionKind::Array) {
      return false;
    }
    const auto &array = static_cast<const ArrayExpression &>(expression);
    if (array.elements.size() < count) {
      return false;
    }
    for (const ExpressionPointer &element : array.elements) {
      if (element->kind == ExpressionKind::Spread) {
        return false;
      }
    }
    return true;
  }

  static Declarator createDeclarator(Span span, const std::string &name, ExpressionPointer value) {
    Declarator declarator;
    declarator.span = span;
    declarator.name = name;
    declarator.initializer = std::move(value);
    return declarator;
  }

  std::string storeTemporary(ExpressionPointer value, std::vector<StatementPointer> &statements) {
    Span span = value->span;
    std::string name = temporaryName();
    auto statement = std::make_unique<VariableStatement>(span, true);
    statement->declarators.push_back(createDeclarator(span, name, std::move(value)));
    statement->declarators.back().isTemporary = true;
    statements.push_back(std::move(statement));
    return name;
  }

  void assignPart(ExpressionPointer target, ExpressionPointer value, std::vector<StatementPointer> &statements) {
    if (isPatternTarget(*target)) {
      assignPattern(std::move(target), std::move(value), statements);
      return;
    }
    requireAssignable(target);
    Span span = target->span;
    auto assign = std::make_unique<AssignExpression>(span, std::nullopt, std::move(target), std::move(value));
    statements.push_back(std::make_unique<ExpressionStatement>(span, std::move(assign)));
  }

  void assignPattern(ExpressionPointer target, ExpressionPointer value, std::vector<StatementPointer> &statements) {
    if (target->kind == ExpressionKind::Object) {
      std::string source = storeTemporary(std::move(value), statements);
      for (ObjectEntry &entry : static_cast<ObjectExpression &>(*target).entries) {
        if (entry.isSpread) {
          throw CompileError(entry.span, "a rest property needs 'let' or 'const'");
        }
        ExpressionPointer part = std::make_unique<MemberExpression>(entry.span, refer(entry.span, source), entry.name);
        assignPart(std::move(entry.value), std::move(part), statements);
      }
      return;
    }
    std::vector<ExpressionPointer> targets = std::move(static_cast<ArrayExpression &>(*target).elements);
    for (const ExpressionPointer &element : targets) {
      if (element->kind == ExpressionKind::Spread) {
        throw CompileError(element->span, "a rest element needs 'let' or 'const'");
      }
    }
    std::vector<ExpressionPointer> parts;
    if (isPlainList(*value, targets.size())) {
      for (ExpressionPointer &element : static_cast<ArrayExpression &>(*value).elements) {
        Span span = element->span;
        if (isLiteral(*element)) {
          parts.push_back(std::move(element));
        } else {
          parts.push_back(refer(span, storeTemporary(std::move(element), statements)));
        }
      }
    } else {
      std::string source = storeTemporary(std::move(value), statements);
      for (size_t position = 0; position < targets.size(); position++) {
        Span span = targets[position]->span;
        parts.push_back(std::make_unique<IndexExpression>(span, refer(span, source), numberOf(span, position)));
      }
    }
    for (size_t position = 0; position < targets.size(); position++) {
      assignPart(std::move(targets[position]), std::move(parts[position]), statements);
    }
  }

  std::unique_ptr<Pattern> parsePattern() {
    auto pattern = std::make_unique<Pattern>();
    pattern->isObject = isPunctuator("{");
    pattern->span = take().span;
    std::string closing = "]";
    if (pattern->isObject) {
      closing = "}";
    }
    while (!isPunctuator(closing)) {
      PatternEntry entry;
      entry.span = current().span;
      if (!pattern->isObject && isPunctuator(",")) {
        take();
        entry.isHole = true;
        pattern->entries.push_back(std::move(entry));
        continue;
      }
      if (acceptPunctuator("...")) {
        entry.isRest = true;
        entry.span = current().span;
        entry.name = expectIdentifier("a variable name").text;
      } else {
        bool hasTarget = true;
        if (pattern->isObject) {
          bool isShorthand = !isPunctuatorAt(index + 1, ":");
          Token property = expectMemberName();
          entry.property = property.text;
          if (isShorthand && property.kind != TokenKind::Identifier) {
            throw CompileError(property.span, "expected a variable name but found " + describe(property));
          }
          entry.name = property.text;
          hasTarget = acceptPunctuator(":");
        }
        if (hasTarget && (isPunctuator("{") || isPunctuator("["))) {
          entry.nested = parsePattern();
          entry.name = temporaryName();
        } else if (hasTarget) {
          entry.span = current().span;
          entry.name = expectIdentifier("a variable name").text;
        }
      }
      if (isPunctuator("=")) {
        fail("default values in destructuring are not supported yet");
      }
      bool isRest = entry.isRest;
      pattern->entries.push_back(std::move(entry));
      if (!acceptPunctuator(",")) {
        break;
      }
      if (isRest) {
        throw CompileError(pattern->entries.back().span, "a rest element must come last");
      }
    }
    expectPunctuator(closing);
    return pattern;
  }

  void bindPart(PatternEntry &entry, ExpressionPointer value, std::vector<Declarator> &declarators) {
    if (entry.nested) {
      bindPattern(*entry.nested, std::move(value), declarators);
      return;
    }
    declarators.push_back(createDeclarator(entry.span, entry.name, std::move(value)));
  }

  void bindPattern(Pattern &pattern, ExpressionPointer value, std::vector<Declarator> &declarators) {
    bool hasRest = !pattern.entries.empty() && pattern.entries.back().isRest;
    if (!pattern.isObject && !hasRest && isPlainList(*value, pattern.entries.size())) {
      std::vector<ExpressionPointer> parts = std::move(static_cast<ArrayExpression &>(*value).elements);
      for (size_t position = 0; position < parts.size(); position++) {
        if (position < pattern.entries.size() && !pattern.entries[position].isHole) {
          bindPart(pattern.entries[position], std::move(parts[position]), declarators);
        } else {
          declarators.push_back(createDeclarator(parts[position]->span, temporaryName(), std::move(parts[position])));
        }
      }
      return;
    }
    std::string source = temporaryName();
    declarators.push_back(createDeclarator(pattern.span, source, std::move(value)));
    declarators.back().isTemporary = true;
    std::set<std::string> taken;
    for (size_t position = 0; position < pattern.entries.size(); position++) {
      PatternEntry &entry = pattern.entries[position];
      Span span = entry.span;
      if (entry.isHole) {
        continue;
      }
      if (pattern.isObject && entry.isRest) {
        auto rest = std::make_unique<ObjectExpression>(span);
        ObjectEntry spread;
        spread.span = span;
        spread.value = refer(span, source);
        spread.isSpread = true;
        spread.excluded = taken;
        rest->entries.push_back(std::move(spread));
        bindPart(entry, std::move(rest), declarators);
      } else if (pattern.isObject) {
        taken.insert(entry.property);
        bindPart(entry, std::make_unique<MemberExpression>(span, refer(span, source), entry.property), declarators);
      } else if (entry.isRest) {
        auto view = std::make_unique<MemberExpression>(span, refer(span, source), "view");
        std::vector<ExpressionPointer> arguments;
        arguments.push_back(numberOf(span, position));
        auto call = std::make_unique<CallExpression>(span, std::move(view), std::move(arguments));
        std::vector<ExpressionPointer> elements;
        elements.push_back(std::make_unique<SpreadExpression>(span, std::move(call)));
        bindPart(entry, std::make_unique<ArrayExpression>(span, std::move(elements)), declarators);
      } else {
        bindPart(entry, std::make_unique<IndexExpression>(span, refer(span, source), numberOf(span, position)),
                 declarators);
      }
    }
  }

  StatementPointer bindStatement(Pattern &pattern, const std::string &source, bool isConst) {
    auto statement = std::make_unique<VariableStatement>(pattern.span, isConst);
    bindPattern(pattern, refer(pattern.span, source), statement->declarators);
    return statement;
  }

  StatementPointer parseTypeDeclaration() {
    bool isInterface = take().text == "interface";
    Token name = take();
    auto statement = std::make_unique<TypeStatement>(name.span);
    statement->name = name.text;
    if (isPunctuator("<")) {
      fail("generics are not supported yet");
    }
    if (!isInterface) {
      expectPunctuator("=");
      statement->type = parseType();
      endStatement();
      return statement;
    }
    if (acceptKeyword("extends")) {
      do {
        statement->bases.push_back(parseTypeName());
      } while (acceptPunctuator(","));
    }
    statement->type = parseObjectType();
    return statement;
  }

  StatementPointer parseEnum() {
    take();
    Token name = expectIdentifier("an enum name");
    auto statement = std::make_unique<EnumStatement>(name.span);
    statement->name = name.text;
    expectPunctuator("{");
    while (!isPunctuator("}")) {
      Token memberName = expectMemberName();
      EnumMember member;
      member.span = memberName.span;
      member.name = memberName.text;
      if (acceptPunctuator("=")) {
        member.value = parseAssignment();
      }
      statement->members.push_back(std::move(member));
      if (!acceptPunctuator(",")) {
        break;
      }
    }
    expectPunctuator("}");
    return statement;
  }

  StatementPointer parseSwitch() {
    auto statement = std::make_unique<SwitchStatement>(take().span);
    statement->value = parseCondition();
    expectPunctuator("{");
    bool hasDefault = false;
    while (!isPunctuator("}")) {
      SwitchClause clause;
      clause.span = current().span;
      if (acceptKeyword("case")) {
        clause.test = parseExpression();
      } else if (acceptKeyword("default")) {
        if (hasDefault) {
          throw CompileError(clause.span, "a switch can have only one 'default'");
        }
        hasDefault = true;
      } else {
        fail("expected 'case' or 'default' but found " + describe(current()));
      }
      expectPunctuator(":");
      clause.body = std::make_unique<BlockStatement>(clause.span);
      while (!isPunctuator("}") && !isKeyword("case") && !isKeyword("default")) {
        if (current().kind == TokenKind::End) {
          throw CompileError(statement->span, "this switch is never closed");
        }
        clause.body->statements.push_back(parseStatement());
      }
      statement->clauses.push_back(std::move(clause));
    }
    take();
    return statement;
  }

  bool startsModifier() const {
    if (current().kind != TokenKind::Identifier || !modifiers.contains(current().text)) {
      return false;
    }
    return following().kind != TokenKind::Punctuator || following().text == "[" || following().text == "{" ||
           following().text == "*";
  }

  Modifiers parseModifiers() {
    Modifiers result;
    while (startsModifier()) {
      std::string word = take().text;
      if (word == "static") {
        result.isStatic = true;
      } else if (word == "readonly") {
        result.isReadonly = true;
      } else if (word == "abstract") {
        result.isAbstract = true;
      } else if (word != "override") {
        result.hasAccess = true;
        if (word == "private") {
          result.access = Access::Private;
        } else if (word == "protected") {
          result.access = Access::Protected;
        }
      }
    }
    return result;
  }

  bool startsAccessor() const {
    return current().kind == TokenKind::Identifier && (current().text == "get" || current().text == "set") &&
           following().kind != TokenKind::Punctuator;
  }

  StatementPointer parseClass() {
    bool isAbstract = false;
    if (isWord("abstract")) {
      take();
      isAbstract = true;
    }
    take();
    Token name = expectIdentifier("a class name");
    auto statement = std::make_unique<ClassStatement>(name.span);
    statement->name = name.text;
    statement->isAbstract = isAbstract;
    if (isPunctuator("<")) {
      fail("generics are not supported yet");
    }
    if (acceptKeyword("extends")) {
      Token base = expectIdentifier("a class name");
      statement->baseName = base.text;
      statement->baseSpan = base.span;
      if (isPunctuator("<")) {
        fail("generics are not supported yet");
      }
    }
    if (isWord("implements")) {
      take();
      do {
        statement->interfaces.push_back(parseTypeName());
      } while (acceptPunctuator(","));
    }
    expectPunctuator("{");
    while (!isPunctuator("}")) {
      if (current().kind == TokenKind::End) {
        throw CompileError(statement->span, "this class is never closed");
      }
      if (!acceptPunctuator(";")) {
        parseClassMember(*statement);
      }
    }
    take();
    return statement;
  }

  void parseClassMember(ClassStatement &statement) {
    if (isWord("static") && isPunctuatorAt(index + 1, "{")) {
      fail("static blocks are not supported yet");
    }
    Modifiers flags = parseModifiers();
    if (isPunctuator("*")) {
      fail("generators are not supported yet");
    }
    if (isPunctuator("@")) {
      fail("decorators are not supported yet");
    }
    if (isWord("async") && following().kind != TokenKind::Punctuator) {
      fail("'async' is not supported yet");
    }
    std::string accessor;
    if (startsAccessor()) {
      accessor = take().text;
    }
    Token name = expectMemberName();
    if (isPunctuator("<")) {
      fail("generics are not supported yet");
    }
    if (isPunctuator("(")) {
      auto method = std::make_unique<FunctionStatement>(name.span);
      method->name = name.text;
      method->kind = FunctionKind::Method;
      method->access = flags.access;
      method->isStatic = flags.isStatic;
      method->isAbstract = flags.isAbstract;
      bool isConstructor = name.text == "constructor" && accessor.empty() && !flags.isStatic;
      if (isConstructor) {
        method->kind = FunctionKind::Constructor;
      } else if (flags.isStatic) {
        method->kind = FunctionKind::Declaration;
      }
      if (flags.isAbstract && !statement.isAbstract) {
        throw CompileError(name.span, "abstract methods need an abstract class");
      }
      parseFunctionRest(*method);
      if (isConstructor) {
        if (statement.constructor) {
          throw CompileError(name.span, "a class can have only one constructor");
        }
        statement.constructor = std::move(method);
      } else if (accessor == "get") {
        statement.getters.push_back(std::move(method));
      } else if (accessor == "set") {
        statement.setters.push_back(std::move(method));
      } else {
        statement.methods.push_back(std::move(method));
      }
      return;
    }
    if (flags.isAbstract) {
      throw CompileError(name.span, "abstract fields are not supported yet");
    }
    ClassField field;
    field.span = name.span;
    field.name = name.text;
    field.access = flags.access;
    field.isReadonly = flags.isReadonly;
    field.isStatic = flags.isStatic;
    if (isPunctuator("?")) {
      fail("optional properties are not supported yet");
    }
    if (isPunctuator("!")) {
      fail("definite assignment is not supported yet");
    }
    if (acceptPunctuator(":")) {
      field.typeNode = parseType();
    }
    if (acceptPunctuator("=")) {
      field.initializer = parseAssignment();
    }
    endStatement();
    statement.fields.push_back(std::move(field));
  }

  std::unique_ptr<BlockStatement> parseBlock() {
    auto block = std::make_unique<BlockStatement>(expectPunctuator("{").span);
    while (!isPunctuator("}")) {
      if (current().kind == TokenKind::End) {
        throw CompileError(block->span, "this '{' is never closed");
      }
      block->statements.push_back(parseStatement());
    }
    take();
    return block;
  }

  bool isDefer() const {
    if (current().kind != TokenKind::Identifier || current().text != "defer" || following().newlineBefore) {
      return false;
    }
    const Token &next = following();
    if (next.kind == TokenKind::Punctuator) {
      return next.text == "{";
    }
    return next.kind == TokenKind::Identifier ||
           (next.kind == TokenKind::Keyword && next.text != "in" && next.text != "instanceof");
  }

  bool isUsing() const {
    return current().kind == TokenKind::Identifier && current().text == "using" && !following().newlineBefore &&
           following().kind == TokenKind::Identifier;
  }

  StatementPointer parseDefer() {
    auto statement = std::make_unique<DeferStatement>(take().span);
    statement->body = parseBody();
    return statement;
  }

  StatementPointer parseBody() {
    if (isKeyword("let") || isKeyword("const") || isKeyword("function") || isKeyword("class") || isKeyword("enum") ||
        isDefer() || isUsing()) {
      fail("a declaration here must be inside a block");
    }
    return parseStatement();
  }

  std::unique_ptr<VariableStatement> parseVariables() {
    Token keyword = take();
    bool isConst = keyword.text == "const" || keyword.text == "using";
    auto statement = std::make_unique<VariableStatement>(keyword.span, isConst);
    statement->isHoisted = keyword.text == "var";
    statement->isUsing = keyword.text == "using";
    do {
      if (!statement->isUsing && (isPunctuator("{") || isPunctuator("["))) {
        std::unique_ptr<Pattern> pattern = parsePattern();
        if (isPunctuator(":")) {
          fail("a type here is not supported yet, declare the value first");
        }
        if (!acceptPunctuator("=")) {
          throw CompileError(pattern->span, "destructuring needs an initial value");
        }
        bindPattern(*pattern, parseAssignment(), statement->declarators);
        continue;
      }
      Declarator declarator;
      Token name = expectIdentifier("a variable name");
      declarator.span = name.span;
      declarator.name = name.text;
      if (isPunctuator("!")) {
        fail("definite assignment is not supported yet");
      }
      if (acceptPunctuator(":")) {
        declarator.annotation = parseType();
      }
      if (acceptPunctuator("=")) {
        declarator.initializer = parseAssignment();
      } else if (isKeyword("in")) {
        fail("for...in is not supported yet");
      } else if (statement->isUsing) {
        throw CompileError(name.span, "'using' needs an initial value");
      } else if (statement->isConst) {
        throw CompileError(name.span, "a const needs an initial value");
      } else if (!declarator.annotation) {
        throw CompileError(name.span, "a variable without an initial value needs a type");
      }
      statement->declarators.push_back(std::move(declarator));
    } while (acceptPunctuator(","));
    return statement;
  }

  StatementPointer parseFunction() {
    auto function = std::make_unique<FunctionStatement>(take().span);
    if (isPunctuator("*")) {
      fail("generators are not supported yet");
    }
    function->name = expectIdentifier("a function name").text;
    if (isPunctuator("<")) {
      fail("generics are not supported yet");
    }
    parseFunctionRest(*function);
    return function;
  }

  void parseFunctionRest(FunctionStatement &function) {
    std::vector<StatementPointer> prologue = parseParameters(function);
    if (acceptPunctuator(":")) {
      function.returnTypeNode = parseType();
    }
    if (function.isAbstract) {
      if (isPunctuator("{")) {
        fail("an abstract method cannot have a body");
      }
      endStatement();
      function.body = std::make_unique<BlockStatement>(function.span);
      return;
    }
    if (!isPunctuator("{")) {
      fail("function overloads are not supported yet");
    }
    function.body = parseBlock();
    addPrologue(function, std::move(prologue));
  }

  static void addPrologue(FunctionStatement &function, std::vector<StatementPointer> prologue) {
    std::vector<StatementPointer> &statements = function.body->statements;
    statements.insert(statements.begin(), std::make_move_iterator(prologue.begin()),
                      std::make_move_iterator(prologue.end()));
  }

  std::vector<StatementPointer> parseParameters(FunctionStatement &function) {
    std::vector<StatementPointer> prologue;
    expectPunctuator("(");
    while (!isPunctuator(")")) {
      Parameter parameter;
      parameter.isRest = acceptPunctuator("...");
      if (function.kind == FunctionKind::Constructor && startsModifier()) {
        Modifiers flags = parseModifiers();
        parameter.isProperty = true;
        parameter.isReadonly = flags.isReadonly;
        parameter.access = flags.access;
      }
      parameter.span = current().span;
      std::string shown = "this parameter";
      if (isPunctuator("{") || isPunctuator("[")) {
        std::unique_ptr<Pattern> pattern = parsePattern();
        parameter.name = temporaryName();
        prologue.push_back(bindStatement(*pattern, parameter.name, false));
      } else {
        parameter.name = expectIdentifier("a parameter name").text;
        shown = "parameter '" + parameter.name + "'";
      }
      if (isPunctuator("?")) {
        fail("optional parameters are not supported yet");
      }
      if (acceptPunctuator(":")) {
        parameter.typeNode = parseType();
      }
      if (acceptPunctuator("=")) {
        if (parameter.isRest) {
          throw CompileError(parameter.span, "a rest parameter cannot have a default value");
        }
        parameter.defaultValue = parseAssignment();
      }
      if (function.kind != FunctionKind::Closure && !parameter.typeNode && !parameter.defaultValue) {
        throw CompileError(parameter.span, shown + " needs a type");
      }
      bool isRest = parameter.isRest;
      function.parameters.push_back(std::move(parameter));
      if (!acceptPunctuator(",")) {
        break;
      }
      if (isRest) {
        throw CompileError(function.parameters.back().span, "a rest parameter must come last");
      }
    }
    expectPunctuator(")");
    return prologue;
  }

  bool startsArrow() {
    if (current().kind == TokenKind::Identifier) {
      return isPunctuatorAt(index + 1, "=>");
    }
    if (!isPunctuator("(")) {
      return false;
    }
    size_t closing = findClosing(index);
    if (isPunctuatorAt(closing + 1, "=>")) {
      return true;
    }
    if (!isPunctuatorAt(closing + 1, ":")) {
      return false;
    }
    size_t start = index;
    std::vector<Token> saved = tokens;
    bool isArrow = false;
    try {
      index = closing + 2;
      parseType();
      isArrow = isPunctuator("=>");
    } catch (const CompileError &) {
      isArrow = false;
    }
    tokens = std::move(saved);
    index = start;
    return isArrow;
  }

  ExpressionPointer parseArrow() {
    Span span = current().span;
    auto function = std::make_unique<FunctionStatement>(span);
    function->kind = FunctionKind::Closure;
    std::vector<StatementPointer> prologue;
    if (current().kind == TokenKind::Identifier) {
      Parameter parameter;
      parameter.span = span;
      parameter.name = take().text;
      function->parameters.push_back(std::move(parameter));
    } else {
      prologue = parseParameters(*function);
    }
    if (acceptPunctuator(":")) {
      function->returnTypeNode = parseType();
    }
    expectPunctuator("=>");
    if (isPunctuator("{")) {
      function->body = parseBlock();
    } else {
      Span start = current().span;
      function->isExpressionBody = true;
      function->body = std::make_unique<BlockStatement>(start);
      auto result = std::make_unique<ReturnStatement>(start);
      result->value = parseAssignment();
      function->body->statements.push_back(std::move(result));
    }
    addPrologue(*function, std::move(prologue));
    return std::make_unique<FunctionExpression>(span, std::move(function));
  }

  ExpressionPointer parseFunctionExpression() {
    Span span = take().span;
    auto function = std::make_unique<FunctionStatement>(span);
    function->kind = FunctionKind::Closure;
    if (isPunctuator("*")) {
      fail("generators are not supported yet");
    }
    if (current().kind == TokenKind::Identifier) {
      function->name = take().text;
    }
    if (isPunctuator("<")) {
      fail("generics are not supported yet");
    }
    parseFunctionRest(*function);
    return std::make_unique<FunctionExpression>(span, std::move(function));
  }

  ExpressionPointer parseObject() {
    auto object = std::make_unique<ObjectExpression>(expectPunctuator("{").span);
    while (!isPunctuator("}")) {
      ObjectEntry entry;
      entry.span = current().span;
      if (acceptPunctuator("...")) {
        entry.isSpread = true;
        entry.value = parseAssignment();
      } else {
        if (startsAccessor()) {
          fail("getters and setters need a class");
        }
        if (isWord("async") && following().kind != TokenKind::Punctuator) {
          fail("'async' is not supported yet");
        }
        Token name = expectMemberName();
        entry.name = name.text;
        if (acceptPunctuator(":")) {
          entry.value = parseAssignment();
        } else if (isPunctuator("(")) {
          auto function = std::make_unique<FunctionStatement>(name.span);
          function->kind = FunctionKind::Closure;
          parseFunctionRest(*function);
          entry.value = std::make_unique<FunctionExpression>(name.span, std::move(function));
        } else if (name.kind == TokenKind::Identifier) {
          entry.value = refer(name.span, name.text);
        } else {
          fail("expected ':' but found " + describe(current()));
        }
      }
      object->entries.push_back(std::move(entry));
      if (!acceptPunctuator(",")) {
        break;
      }
    }
    expectPunctuator("}");
    return object;
  }

  ExpressionPointer parseCondition() {
    expectPunctuator("(");
    ExpressionPointer condition = parseExpression();
    expectPunctuator(")");
    return condition;
  }

  StatementPointer parseIf() {
    auto statement = std::make_unique<IfStatement>(take().span);
    statement->condition = parseCondition();
    statement->whenTrue = parseBody();
    if (acceptKeyword("else")) {
      statement->whenFalse = parseBody();
    }
    return statement;
  }

  StatementPointer parseWhile() {
    auto statement = std::make_unique<WhileStatement>(StatementKind::While, take().span);
    statement->condition = parseCondition();
    statement->body = parseBody();
    return statement;
  }

  StatementPointer parseDoWhile() {
    auto statement = std::make_unique<WhileStatement>(StatementKind::DoWhile, take().span);
    statement->body = parseBody();
    if (!acceptKeyword("while")) {
      fail("expected 'while' but found " + describe(current()));
    }
    statement->condition = parseCondition();
    acceptPunctuator(";");
    return statement;
  }

  StatementPointer parseFor() {
    Span span = take().span;
    auto statement = std::make_unique<ForStatement>(span);
    if (isKeyword("await")) {
      fail("'for await' is not supported yet");
    }
    expectPunctuator("(");
    if (startsForOf()) {
      return parseForOf(span);
    }
    if (!isPunctuator(";")) {
      if (isKeyword("let") || isKeyword("const") || isKeyword("var")) {
        statement->initializer = parseVariables();
      } else {
        Span start = current().span;
        statement->initializer = std::make_unique<ExpressionStatement>(start, parseExpression());
        if (isWord("of")) {
          fail("'for...of' needs 'let' or 'const' before the variable name");
        }
      }
    }
    expectPunctuator(";");
    if (!isPunctuator(";")) {
      statement->condition = parseExpression();
    }
    expectPunctuator(";");
    if (!isPunctuator(")")) {
      statement->update = parseExpression();
    }
    expectPunctuator(")");
    statement->body = parseBody();
    return statement;
  }

  bool isWord(const std::string &text) const {
    return current().kind == TokenKind::Identifier && current().text == text;
  }

  bool startsForOf() const {
    if ((!isKeyword("let") && !isKeyword("const") && !isKeyword("var")) || index + 2 >= tokens.size()) {
      return false;
    }
    if (isPunctuatorAt(index + 1, "{") || isPunctuatorAt(index + 1, "[")) {
      const Token &next = tokens[std::min(findClosing(index + 1) + 1, tokens.size() - 1)];
      return next.kind == TokenKind::Identifier && next.text == "of";
    }
    const Token &word = tokens[index + 2];
    return following().kind == TokenKind::Identifier && word.kind == TokenKind::Identifier && word.text == "of";
  }

  StatementPointer parseForOf(Span span) {
    auto statement = std::make_unique<ForOfStatement>(span);
    statement->isConst = take().text == "const";
    StatementPointer binding;
    statement->nameSpan = current().span;
    if (current().kind == TokenKind::Identifier) {
      statement->name = take().text;
    } else {
      std::unique_ptr<Pattern> pattern = parsePattern();
      statement->name = temporaryName();
      binding = bindStatement(*pattern, statement->name, statement->isConst);
    }
    take();
    statement->iterable = parseAssignment();
    expectPunctuator(")");
    statement->body = parseBody();
    if (binding) {
      auto block = std::make_unique<BlockStatement>(statement->nameSpan);
      block->statements.push_back(std::move(binding));
      block->statements.push_back(std::move(statement->body));
      statement->body = std::move(block);
    }
    return statement;
  }

  StatementPointer parseReturn() {
    auto statement = std::make_unique<ReturnStatement>(take().span);
    bool ends = isPunctuator(";") || isPunctuator("}") || current().kind == TokenKind::End || current().newlineBefore;
    if (!ends) {
      statement->value = parseExpression();
    }
    endStatement();
    return statement;
  }

  StatementPointer parseJump() {
    Token keyword = take();
    std::string label;
    if (current().kind == TokenKind::Identifier && !current().newlineBefore) {
      label = take().text;
    }
    endStatement();
    StatementKind kind = StatementKind::Continue;
    if (keyword.text == "break") {
      kind = StatementKind::Break;
    }
    auto statement = std::make_unique<JumpStatement>(kind, keyword.span);
    statement->label = label;
    return statement;
  }

  ExpressionPointer parseExpression() {
    ExpressionPointer expression = parseAssignment();
    while (isPunctuator(",")) {
      Span span = take().span;
      expression = std::make_unique<CommaExpression>(span, std::move(expression), parseAssignment());
    }
    return expression;
  }

  static void requireAssignable(const ExpressionPointer &target) {
    if (target->kind != ExpressionKind::Identifier && target->kind != ExpressionKind::Index &&
        target->kind != ExpressionKind::Member) {
      throw CompileError(target->span, "this cannot be assigned to");
    }
  }

  ExpressionPointer parseAssignment() {
    if (startsArrow()) {
      return parseArrow();
    }
    ExpressionPointer target = parseConditional();
    const Token &token = current();
    if (token.kind != TokenKind::Punctuator) {
      return target;
    }
    if (token.text == "&&=" || token.text == "||=" || token.text == "??=") {
      fail("'" + token.text + "' is not supported yet");
    }
    std::optional<BinaryOperator> operation;
    if (compoundAssignments.contains(token.text)) {
      operation = binaryOperators.at(token.text.substr(0, token.text.size() - 1));
    } else if (token.text != "=") {
      return target;
    }
    if (operation || !isPatternTarget(*target)) {
      requireAssignable(target);
    }
    Span span = take().span;
    ExpressionPointer value = parseAssignment();
    return std::make_unique<AssignExpression>(span, operation, std::move(target), std::move(value));
  }

  ExpressionPointer parseConditional() {
    ExpressionPointer condition = parseBinary(1);
    if (!isPunctuator("?")) {
      return condition;
    }
    Span span = take().span;
    ExpressionPointer whenTrue = parseAssignment();
    expectPunctuator(":");
    ExpressionPointer whenFalse = parseAssignment();
    return std::make_unique<ConditionalExpression>(span, std::move(condition), std::move(whenTrue),
                                                   std::move(whenFalse));
  }

  ExpressionPointer parseBinary(int minimum) {
    ExpressionPointer left = parseUnary();
    while (true) {
      const Token &token = current();
      if (token.kind == TokenKind::Keyword && (token.text == "in" || token.text == "instanceof")) {
        fail("'" + token.text + "' is not supported yet");
      }
      if (token.kind == TokenKind::Identifier && !token.newlineBefore &&
          (token.text == "as" || token.text == "satisfies")) {
        fail("'" + token.text + "' is not supported yet");
      }
      if (isPunctuator("??")) {
        fail("'??' is not supported yet");
      }
      if (token.kind != TokenKind::Punctuator) {
        return left;
      }
      auto precedence = precedences.find(token.text);
      if (precedence == precedences.end() || precedence->second < minimum) {
        return left;
      }
      Token operation = take();
      int next = precedence->second + 1;
      if (operation.text == "**") {
        next = precedence->second;
      }
      ExpressionPointer right = parseBinary(next);
      if (operation.text == "&&" || operation.text == "||") {
        left = std::make_unique<LogicalExpression>(operation.span, operation.text == "&&", std::move(left),
                                                   std::move(right));
      } else {
        left = std::make_unique<BinaryExpression>(operation.span, binaryOperators.at(operation.text),
                                                  std::move(left), std::move(right));
      }
    }
  }

  ExpressionPointer parseUnary() {
    const Token &token = current();
    if (token.kind == TokenKind::Keyword && (token.text == "typeof" || token.text == "void" ||
                                             token.text == "delete" || token.text == "await")) {
      fail("'" + token.text + "' is not supported yet");
    }
    if (isPunctuator("++") || isPunctuator("--")) {
      Token operation = take();
      ExpressionPointer target = parseUnary();
      requireAssignable(target);
      return std::make_unique<UpdateExpression>(operation.span, operation.text == "++", true, std::move(target));
    }
    std::optional<UnaryOperator> operation;
    if (isPunctuator("+")) {
      operation = UnaryOperator::Plus;
    } else if (isPunctuator("-")) {
      operation = UnaryOperator::Negate;
    } else if (isPunctuator("!")) {
      operation = UnaryOperator::Not;
    } else if (isPunctuator("~")) {
      operation = UnaryOperator::BitNot;
    }
    if (!operation) {
      return parsePostfix();
    }
    Span span = take().span;
    ExpressionPointer operand = parseUnary();
    if (isPunctuator("**")) {
      fail("add parentheses to show which side of '**' the unary operator belongs to");
    }
    return std::make_unique<UnaryExpression>(span, *operation, std::move(operand));
  }

  ExpressionPointer parsePostfix() {
    ExpressionPointer expression = parsePrimary();
    while (current().kind == TokenKind::Punctuator) {
      if (isPunctuator("(")) {
        expression = parseCall(std::move(expression));
      } else if (acceptPunctuator(".")) {
        Token property = current();
        if (property.kind != TokenKind::Identifier && property.kind != TokenKind::Keyword) {
          fail("expected a property name but found " + describe(property));
        }
        take();
        expression = std::make_unique<MemberExpression>(property.span, std::move(expression), property.text);
      } else if (isPunctuator("[")) {
        Span span = take().span;
        ExpressionPointer position = parseExpression();
        expectPunctuator("]");
        expression = std::make_unique<IndexExpression>(span, std::move(expression), std::move(position));
      } else if (isPunctuator("?.")) {
        fail("'?.' is not supported yet");
      } else if (isPunctuator("!") && !current().newlineBefore) {
        fail("the non-null '!' is not supported yet");
      } else if ((isPunctuator("++") || isPunctuator("--")) && !current().newlineBefore) {
        requireAssignable(expression);
        Token operation = take();
        return std::make_unique<UpdateExpression>(operation.span, operation.text == "++", false,
                                                  std::move(expression));
      } else {
        break;
      }
    }
    if (current().kind == TokenKind::Template && current().startsTemplate && !current().newlineBefore) {
      fail("tagged templates are not supported yet");
    }
    return expression;
  }

  ExpressionPointer parseCall(ExpressionPointer callee) {
    Span span = callee->span;
    return std::make_unique<CallExpression>(span, std::move(callee), parseArguments());
  }

  std::vector<ExpressionPointer> parseArguments() {
    expectPunctuator("(");
    std::vector<ExpressionPointer> arguments;
    while (!isPunctuator(")")) {
      arguments.push_back(parseSpreadable());
      if (!acceptPunctuator(",")) {
        break;
      }
    }
    expectPunctuator(")");
    return arguments;
  }

  ExpressionPointer parseSpreadable() {
    if (isPunctuator("...")) {
      Span span = take().span;
      return std::make_unique<SpreadExpression>(span, parseAssignment());
    }
    return parseAssignment();
  }

  ExpressionPointer parseArray() {
    Span span = take().span;
    std::vector<ExpressionPointer> elements;
    while (!isPunctuator("]")) {
      if (isPunctuator(",")) {
        fail("empty array slots are not supported");
      }
      elements.push_back(parseSpreadable());
      if (!acceptPunctuator(",")) {
        break;
      }
    }
    expectPunctuator("]");
    return std::make_unique<ArrayExpression>(span, std::move(elements));
  }

  ExpressionPointer parseNew() {
    Span span = take().span;
    if (isKeyword("class")) {
      fail("class expressions are not supported yet");
    }
    if (current().kind != TokenKind::Identifier) {
      fail("expected a class name but found " + describe(current()));
    }
    TypeNode type = parseTypeName();
    std::vector<ExpressionPointer> arguments;
    if (isPunctuator("(")) {
      arguments = parseArguments();
    }
    return std::make_unique<NewExpression>(span, std::move(type), std::move(arguments));
  }

  ExpressionPointer parseTemplate() {
    auto expression = std::make_unique<TemplateExpression>(current().span);
    while (true) {
      Token chunk = take();
      if (!chunk.text.empty()) {
        expression->parts.push_back(std::make_unique<StringExpression>(chunk.span, chunk.text));
      }
      if (chunk.endsTemplate) {
        return expression;
      }
      expression->parts.push_back(parseExpression());
      if (current().kind != TokenKind::Template || current().startsTemplate) {
        fail("expected '}' but found " + describe(current()));
      }
    }
  }

  ExpressionPointer parsePrimary() {
    const Token &token = current();
    Span span = token.span;
    if (token.kind == TokenKind::Number) {
      return std::make_unique<NumberExpression>(span, take().number);
    }
    if (token.kind == TokenKind::String) {
      return std::make_unique<StringExpression>(span, take().text);
    }
    if (token.kind == TokenKind::Template && token.startsTemplate) {
      return parseTemplate();
    }
    if (isKeyword("new")) {
      return parseNew();
    }
    if (token.kind == TokenKind::Identifier) {
      return std::make_unique<IdentifierExpression>(span, take().text);
    }
    if (isKeyword("true") || isKeyword("false")) {
      return std::make_unique<BooleanExpression>(span, take().text == "true");
    }
    if (isKeyword("this") || isKeyword("super")) {
      return refer(span, take().text);
    }
    if (isKeyword("function")) {
      return parseFunctionExpression();
    }
    if (isKeyword("class")) {
      fail("class expressions are not supported yet");
    }
    if (acceptPunctuator("(")) {
      ExpressionPointer expression = parseExpression();
      expectPunctuator(")");
      return expression;
    }
    if (isPunctuator("[")) {
      return parseArray();
    }
    if (isPunctuator("{")) {
      return parseObject();
    }
    if (isPunctuator("/") || isPunctuator("/=")) {
      fail("regular expressions are not supported yet");
    }
    if (token.kind == TokenKind::Keyword) {
      fail("'" + token.text + "' is not supported yet");
    }
    fail("expected an expression but found " + describe(token));
  }
};

}

Program parse(const std::string &text) {
  return Parser(tokenize(text)).run();
}

}
