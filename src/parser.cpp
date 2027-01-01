#include "parser.hpp"

#include "lexer.hpp"

#include <algorithm>
#include <iterator>
#include <map>
#include <unordered_map>
#include <unordered_set>

namespace mero {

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
    {"??", 1}, {"in", 7}, {"instanceof", 7},
    {"||", 1}, {"&&", 2}, {"|", 3},  {"^", 4},   {"&", 5},   {"==", 6},  {"!=", 6},
    {"===", 6}, {"!==", 6}, {"<", 7}, {"<=", 7}, {">", 7},   {">=", 7},  {"<<", 8},
    {">>", 8}, {">>>", 8}, {"+", 9}, {"-", 9},   {"*", 10},  {"/", 10},  {"%", 10},
    {"**", 11},
};

const std::unordered_map<std::string, LogicalOperator> logicalOperators = {
    {"&&", LogicalOperator::And},
    {"||", LogicalOperator::Or},
    {"??", LogicalOperator::Coalesce},
};

const std::unordered_set<std::string> compoundAssignments = {
    "+=", "-=", "*=", "/=", "%=", "**=", "&=", "|=", "^=", "<<=", ">>=", ">>>=",
};

const std::unordered_set<std::string> declarationWords = {
    "namespace", "module", "declare",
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
  ExpressionPointer fallback;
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

  Module run() {
    Module module;
    while (current().kind != TokenKind::End) {
      if (isKeyword("import")) {
        parseImport(module);
      } else if (isKeyword("export")) {
        parseExport(module);
      } else if (startsForeignModule()) {
        module.foreignModules.insert(parseForeignName());
        skipBlock();
      } else {
        module.statements.push_back(parseStatement());
      }
    }
    module.hasPattern = hasPattern;
    return module;
  }

  Module runForeign(const std::string &name) {
    Module module;
    while (current().kind != TokenKind::End) {
      if (startsForeignModule()) {
        if (parseForeignName() == name) {
          parseForeignBlock(module);
        } else {
          skipBlock();
        }
      } else if (isPunctuator("{")) {
        skipBlock();
      } else {
        take();
      }
    }
    return module;
  }

private:
  bool hasPattern = false;
  std::vector<Token> tokens;
  size_t index = 0;
  size_t temporaries = 0;
  std::vector<std::string> assignments;
  std::vector<std::unique_ptr<FunctionStatement>> pendingOverloads;
  bool isInGenerator = false;
  std::map<size_t, Token> splitTokens;

  bool startsForeignModule() const {
    return isWord("declare") && following().text == "module" && index + 2 < tokens.size() &&
           tokens[index + 2].kind == TokenKind::String;
  }

  std::string parseForeignName() {
    take();
    take();
    Token name = take();
    bool isValid = name.text.starts_with("c:") && name.text.size() > 2 &&
                   std::all_of(name.text.begin() + 2, name.text.end(), [](unsigned char character) {
                     return std::isalnum(character) || character == '_' || character == '-' || character == '.' ||
                            character == '+';
                   });
    if (!isValid) {
      throw CompileError(name.span, "a declared module needs the name of a C library, such as \"c:sqlite3\"");
    }
    if (!isPunctuator("{")) {
      fail("expected '{' but found " + describe(current()));
    }
    return name.text;
  }

  void skipBlock() {
    Span span = current().span;
    size_t depth = 0;
    do {
      if (current().kind == TokenKind::End) {
        throw CompileError(span, "this '{' is never closed");
      }
      if (isPunctuator("{")) {
        depth++;
      } else if (isPunctuator("}")) {
        depth--;
      }
      take();
    } while (depth > 0);
  }

  void parseForeignBlock(Module &module) {
    expectPunctuator("{");
    while (!isPunctuator("}")) {
      if (current().kind == TokenKind::End) {
        fail("expected '}' but found " + describe(current()));
      }
      if (isKeyword("import")) {
        parseImport(module);
        continue;
      }
      if (isKeyword("export")) {
        take();
      }
      parseForeignDeclaration(module);
    }
    take();
  }

  void parseForeignDeclaration(Module &module) {
    if (isKeyword("function")) {
      module.statements.push_back(parseForeignFunction());
    } else if (isWord("interface") || isWord("type")) {
      bool isInterface = isWord("interface");
      StatementPointer statement = parseTypeDeclaration();
      auto &type = static_cast<TypeStatement &>(*statement);
      if (isInterface && type.generic) {
        throw CompileError(type.span, "a C struct cannot have type parameters");
      }
      type.isForeign = isInterface;
      module.statements.push_back(std::move(statement));
    } else if (isKeyword("enum")) {
      module.statements.push_back(parseEnum());
    } else if (isKeyword("const")) {
      StatementPointer statement = parseVariables();
      endStatement();
      for (const Declarator &declarator : static_cast<const VariableStatement &>(*statement).declarators) {
        const Expression *value = declarator.initializer.get();
        if (value->kind == ExpressionKind::Unary) {
          value = static_cast<const UnaryExpression &>(*value).operand.get();
        }
        if (value->kind != ExpressionKind::Number && value->kind != ExpressionKind::String) {
          throw CompileError(value->span, "a constant of a C library needs a number or a string");
        }
        module.exports.push_back({declarator.span, declarator.name, declarator.name, false, std::nullopt});
      }
      module.statements.push_back(std::move(statement));
      return;
    } else {
      fail("expected a function, interface, type, enum or const but found " + describe(current()));
    }
    const Statement &statement = *module.statements.back();
    std::string name = declaredName(statement);
    module.exports.push_back({statement.span, name, name, false, std::nullopt});
  }

  StatementPointer parseForeignFunction() {
    take();
    Token name = expectIdentifier("a function name");
    auto function = std::make_unique<FunctionStatement>(name.span);
    function->name = name.text;
    function->isNative = true;
    function->isForeign = true;
    parseFunctionRest(*function);
    if (!function->isSignature || !function->returnTypeNode) {
      throw CompileError(name.span, "a C function needs a return type and no body");
    }
    if (!function->parameters.empty() && function->parameters.back().isRest) {
      const Parameter &rest = function->parameters.back();
      bool isPlain = rest.typeNode && rest.typeNode->name == "Array" && rest.typeNode->arguments.size() == 1 &&
                     rest.typeNode->arguments[0].name == "CValue";
      if (!isPlain) {
        throw CompileError(rest.span, "the rest parameter of a C function needs the type CValue[]");
      }
      function->isVariadic = true;
      function->parameters.pop_back();
    }
    for (const Parameter &parameter : function->parameters) {
      if (parameter.defaultValue || !parameter.typeNode) {
        throw CompileError(parameter.span, "a parameter of a C function needs a type and no default value");
      }
    }
    return function;
  }

  std::vector<Token> tokensSince(size_t start) const {
    std::vector<Token> result(tokens.begin() + static_cast<std::ptrdiff_t>(start),
                              tokens.begin() + static_cast<std::ptrdiff_t>(index));
    for (const auto &[position, token] : splitTokens) {
      if (position >= start && position < index) {
        result[position - start] = token;
      }
    }
    Token end = tokens.back();
    end.newlineBefore = true;
    result.push_back(std::move(end));
    return result;
  }

  std::shared_ptr<Blueprint> parseTypeParameters() {
    if (!acceptPunctuator("<")) {
      return nullptr;
    }
    auto blueprint = std::make_shared<Blueprint>();
    do {
      TypeParameter parameter;
      Token name = expectIdentifier("a type parameter name");
      parameter.span = name.span;
      parameter.name = name.text;
      if (acceptKeyword("extends")) {
        parameter.constraint = parseType();
      }
      if (acceptPunctuator("=")) {
        parameter.fallback = parseType();
      }
      blueprint->parameters.push_back(std::move(parameter));
    } while (acceptPunctuator(",") && !isPunctuator(">"));
    closeTypeArguments();
    return blueprint;
  }

  void finishBlueprint(const std::shared_ptr<Blueprint> &blueprint, size_t start) const {
    if (blueprint) {
      blueprint->create = [tokens = tokensSince(start)]() { return Parser(tokens).parseStatement(); };
    }
  }

  void finishMethodBlueprint(const std::shared_ptr<Blueprint> &blueprint, size_t start) const {
    if (blueprint) {
      blueprint->create = [tokens = tokensSince(start)]() -> StatementPointer {
        ClassStatement holder(tokens[0].span);
        Parser(tokens).parseClassMember(holder);
        return std::move(holder.methods.at(0));
      };
    }
  }

  bool startsTypeArguments() const {
    if (!isPunctuator("<")) {
      return false;
    }
    static const std::unordered_set<std::string> allowed = {"<", ">", ">>", ">>>", ",", "[", "]", "|", "{", "}",
                                                            ":", ";", "(", ")", ".", "=>", "?", "-", "&"};
    static const std::unordered_set<std::string> words = {"void", "null", "true", "false"};
    int depth = 0;
    for (size_t position = index; position < tokens.size(); position++) {
      const Token &token = tokens[position];
      if (token.kind == TokenKind::Keyword && !words.contains(token.text)) {
        return false;
      }
      if (token.kind == TokenKind::End || token.kind == TokenKind::Template) {
        return false;
      }
      if (token.kind != TokenKind::Punctuator) {
        continue;
      }
      if (!allowed.contains(token.text)) {
        return false;
      }
      if (token.text == "<") {
        depth++;
      } else if (token.text[0] == '>') {
        depth -= static_cast<int>(token.text.size());
      }
      if (depth <= 0) {
        return depth == 0 && isPunctuatorAt(position + 1, "(");
      }
    }
    return false;
  }

  std::vector<TypeNode> parseCallTypeArguments() {
    std::vector<TypeNode> result;
    expectPunctuator("<");
    do {
      result.push_back(parseTypeArgument());
    } while (acceptPunctuator(","));
    closeTypeArguments();
    return result;
  }

  void noteAssignment(const Expression &target) {
    if (target.kind == ExpressionKind::Identifier) {
      assignments.push_back(static_cast<const IdentifierExpression &>(target).name);
    } else if (target.kind == ExpressionKind::Member) {
      assignments.push_back("." + static_cast<const MemberExpression &>(target).property);
    }
  }

  std::set<std::string> assignedSince(size_t start) const {
    return {assignments.begin() + static_cast<std::ptrdiff_t>(start), assignments.end()};
  }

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
      splitTokens.try_emplace(index, token);
      token.text.erase(0, 1);
      token.span.offset++;
      token.span.column++;
      return;
    }
    expectPunctuator(">");
  }

  TypeNode parseTypeArgument() {
    bool endsNext = following().kind == TokenKind::Punctuator && (following().text == "," || following().text[0] == '>');
    if (current().kind != TokenKind::Number || !endsNext) {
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

  bool startsIteratorName() const {
    return isPunctuator("[") && index + 4 < tokens.size() && tokens[index + 1].text == "Symbol" &&
           isPunctuatorAt(index + 2, ".") && tokens[index + 3].text == "iterator" && isPunctuatorAt(index + 4, "]");
  }

  Token expectMemberName() {
    if (startsIteratorName()) {
      Token token = take();
      index += 4;
      token.kind = TokenKind::Identifier;
      token.text = "[Symbol.iterator]";
      return token;
    }
    if (isPunctuator("[")) {
      fail("computed property names are not supported yet");
    }
    TokenKind kind = current().kind;
    if (kind != TokenKind::Identifier && kind != TokenKind::Keyword && kind != TokenKind::String &&
        kind != TokenKind::Number) {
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

  static TypeNode orUndefined(TypeNode type) {
    TypeNode missing;
    missing.kind = TypeNodeKind::Literal;
    missing.span = type.span;
    missing.literal = Type::Undefined;
    TypeNode node;
    node.kind = TypeNodeKind::Union;
    node.span = type.span;
    node.arguments.push_back(std::move(type));
    node.arguments.push_back(std::move(missing));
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
      bool isIndexed = isPunctuator("[") && !startsIteratorName();
      if (isIndexed && node.members.empty()) {
        return parseRecordType(std::move(node));
      }
      if (isIndexed || isPunctuator("(") || isPunctuator("<") || isKeyword("new")) {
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
      member.isOptional = acceptPunctuator("?");
      if (isPunctuator("<")) {
        fail("generics are not supported yet");
      }
      if (member.isOptional && isPunctuator("(")) {
        fail("optional methods are not supported yet");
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
        if (member.isOptional) {
          member.type = orUndefined(std::move(member.type));
        }
      }
      node.members.push_back(std::move(member));
      endMember();
    }
    take();
    return node;
  }

  TypeNode parseRecordType(TypeNode node) {
    node.kind = TypeNodeKind::Mapped;
    expectPunctuator("[");
    node.name = expectIdentifier("a name").text;
    if (!acceptPunctuator(":")) {
      fail("expected ':' but found " + describe(current()));
    }
    node.arguments.push_back(parseType());
    expectPunctuator("]");
    expectPunctuator(":");
    node.arguments.push_back(parseType());
    if (!isPunctuator("}")) {
      endMember();
    }
    if (!isPunctuator("}")) {
      fail("a type with [key: string] cannot have other properties yet");
    }
    take();
    return node;
  }

  std::string parseQualifiers() {
    std::string result;
    while (acceptPunctuator(".")) {
      result += "." + expectIdentifier("a name").text;
    }
    return result;
  }

  TypeNode parseTypeName() {
    if (current().kind != TokenKind::Identifier && !isKeyword("void")) {
      fail("this kind of type is not supported yet");
    }
    Token token = take();
    TypeNode node;
    node.span = token.span;
    node.name = token.text + parseQualifiers();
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

  bool startsLiteralType() const {
    return current().kind == TokenKind::String || current().kind == TokenKind::Number || isKeyword("true") ||
           isKeyword("false") || isKeyword("null") ||
           (isPunctuator("-") && following().kind == TokenKind::Number);
  }

  TypeNode parseLiteralType() {
    TypeNode node;
    node.kind = TypeNodeKind::Literal;
    node.span = current().span;
    double sign = 1;
    if (acceptPunctuator("-")) {
      sign = -1;
    }
    Token token = take();
    if (token.kind == TokenKind::String) {
      node.literal = textLiteral(token.text);
    } else if (token.kind == TokenKind::Number) {
      node.literal = numberLiteral(sign * token.number.value);
    } else if (token.text == "null") {
      node.literal = Type::Null;
    } else {
      node.literal = booleanLiteral(token.text == "true");
    }
    return node;
  }

  TypeNode parseType() {
    TypeNode checked = parseTypeList("|");
    if (!isKeyword("extends") || current().newlineBefore) {
      return checked;
    }
    TypeNode node;
    node.kind = TypeNodeKind::Conditional;
    node.span = take().span;
    node.arguments.push_back(std::move(checked));
    node.arguments.push_back(parseTypeList("|"));
    expectPunctuator("?");
    node.arguments.push_back(parseType());
    expectPunctuator(":");
    node.arguments.push_back(parseType());
    return node;
  }

  TypeNode parseTypeList(const std::string &separator) {
    Span span = current().span;
    auto parseNext = [&]() {
      if (separator == "|") {
        return parseTypeList("&");
      }
      return parseTypeOperator();
    };
    acceptPunctuator(separator);
    TypeNode first = parseNext();
    if (!isPunctuator(separator)) {
      return first;
    }
    TypeNode node;
    node.kind = TypeNodeKind::Union;
    if (separator == "&") {
      node.kind = TypeNodeKind::Intersection;
    }
    node.span = span;
    node.arguments.push_back(std::move(first));
    while (acceptPunctuator(separator)) {
      node.arguments.push_back(parseNext());
    }
    return node;
  }

  bool startsTypeAfterWord() const {
    const Token &next = following();
    if (next.newlineBefore) {
      return false;
    }
    if (next.kind != TokenKind::Punctuator) {
      return next.kind != TokenKind::End && next.text != "extends";
    }
    return next.text == "(" || next.text == "[" || next.text == "{";
  }

  TypeNode parseTypeOperator() {
    TypeNode node;
    node.span = current().span;
    if (isKeyword("typeof")) {
      take();
      node.kind = TypeNodeKind::TypeOf;
      node.name = expectIdentifier("a variable name").text + parseQualifiers();
      return parseTypeSuffixes(std::move(node));
    }
    bool isReadonly = isWord("readonly");
    if ((isReadonly || isWord("keyof")) && startsTypeAfterWord()) {
      take();
      node.kind = TypeNodeKind::KeyOf;
      if (isReadonly) {
        node.kind = TypeNodeKind::Readonly;
      }
      node.arguments.push_back(parseTypeOperator());
      return node;
    }
    if (isWord("infer") && following().kind == TokenKind::Identifier) {
      take();
      node.kind = TypeNodeKind::Infer;
      node.name = take().text;
      return node;
    }
    return parseSingleType();
  }

  TypeNode parseTupleType() {
    TypeNode node;
    node.kind = TypeNodeKind::Tuple;
    node.span = expectPunctuator("[").span;
    while (!isPunctuator("]")) {
      if (isPunctuator("...")) {
        fail("rest elements in a tuple are not supported yet");
      }
      if (current().kind == TokenKind::Identifier && isPunctuatorAt(index + 1, ":")) {
        take();
        take();
      }
      node.arguments.push_back(parseType());
      if (isPunctuator("?")) {
        fail("optional elements in a tuple are not supported yet");
      }
      if (!acceptPunctuator(",")) {
        break;
      }
    }
    expectPunctuator("]");
    return node;
  }

  int parseMappedModifier(const std::string &text) {
    int change = 1;
    if (isPunctuator("-") || isPunctuator("+")) {
      if (take().text == "-") {
        change = -1;
      }
    }
    if (text == "?") {
      if (acceptPunctuator("?")) {
        return change;
      }
      return 0;
    }
    if (isWord(text)) {
      take();
      return change;
    }
    return 0;
  }

  bool startsMappedType() const {
    size_t position = index + 1;
    if (isPunctuatorAt(position, "+") || isPunctuatorAt(position, "-")) {
      position++;
    }
    if (position < tokens.size() && tokens[position].kind == TokenKind::Identifier && tokens[position].text == "readonly") {
      position++;
    }
    return isPunctuatorAt(position, "[") && position + 2 < tokens.size() &&
           tokens[position + 1].kind == TokenKind::Identifier && tokens[position + 2].kind == TokenKind::Keyword &&
           tokens[position + 2].text == "in";
  }

  TypeNode parseMappedType() {
    TypeNode node;
    node.kind = TypeNodeKind::Mapped;
    node.span = expectPunctuator("{").span;
    node.readonlyChange = parseMappedModifier("readonly");
    expectPunctuator("[");
    node.name = take().text;
    take();
    node.arguments.push_back(parseType());
    std::optional<TypeNode> renamed;
    if (isWord("as")) {
      take();
      renamed = parseType();
    }
    expectPunctuator("]");
    node.optionalChange = parseMappedModifier("?");
    expectPunctuator(":");
    node.arguments.push_back(parseType());
    if (renamed) {
      node.arguments.push_back(std::move(*renamed));
    }
    acceptPunctuator(";");
    expectPunctuator("}");
    return node;
  }

  TypeNode parseTemplateType() {
    TypeNode node;
    node.kind = TypeNodeKind::Template;
    node.span = current().span;
    while (true) {
      Token token = take();
      node.texts.push_back(token.text);
      if (token.endsTemplate) {
        return node;
      }
      node.arguments.push_back(parseType());
      if (current().kind != TokenKind::Template) {
        fail("expected '}' but found " + describe(current()));
      }
    }
  }

  TypeNode parseTypeSuffixes(TypeNode node) {
    while (isPunctuator("[") && !current().newlineBefore) {
      take();
      TypeNode outer;
      outer.span = node.span;
      if (acceptPunctuator("]")) {
        outer.name = "Array";
        outer.arguments.push_back(std::move(node));
      } else {
        outer.kind = TypeNodeKind::Access;
        outer.arguments.push_back(std::move(node));
        outer.arguments.push_back(parseType());
        expectPunctuator("]");
      }
      node = std::move(outer);
    }
    return node;
  }

  TypeNode parseSingleType() {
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
    } else if (isPunctuator("[")) {
      node = parseTupleType();
    } else if (isPunctuator("{") && startsMappedType()) {
      node = parseMappedType();
    } else if (isPunctuator("{")) {
      node = parseObjectType();
    } else if (current().kind == TokenKind::Template) {
      node = parseTemplateType();
    } else if (startsLiteralType()) {
      node = parseLiteralType();
    } else {
      node = parseTypeName();
    }
    return parseTypeSuffixes(std::move(node));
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
      if (token.text == "declare" && startsDeclaration && following().text == "function") {
        return parseNative();
      }
      if (startsAsyncFunction()) {
        return parseFunction();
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

  struct ModuleName {
    Span span;
    std::string name;
    std::string alias;
    bool isTypeOnly = false;
    bool isAliased = false;
  };

  bool isTypeModifier() const {
    if (!isWord("type")) {
      return false;
    }
    if (following().kind == TokenKind::Punctuator) {
      return following().text == "{" || following().text == "*";
    }
    bool namesDefault = following().text == "from" && index + 2 < tokens.size() &&
                        tokens[index + 2].kind == TokenKind::String;
    return following().kind == TokenKind::Identifier && !namesDefault;
  }

  Token expectExportName() {
    if (current().kind != TokenKind::Identifier && current().kind != TokenKind::Keyword) {
      fail("expected a name but found " + describe(current()));
    }
    return take();
  }

  std::vector<ModuleName> parseModuleNames() {
    std::vector<ModuleName> names;
    expectPunctuator("{");
    while (!isPunctuator("}")) {
      ModuleName entry;
      bool hasModifier = isWord("type") && following().kind != TokenKind::Punctuator && following().text != "as";
      if (hasModifier) {
        take();
        entry.isTypeOnly = true;
      }
      Token name = expectExportName();
      entry.span = name.span;
      entry.name = name.text;
      entry.alias = name.text;
      entry.isAliased = name.kind == TokenKind::Identifier;
      if (isWord("as")) {
        take();
        Token alias = expectExportName();
        entry.alias = alias.text;
        entry.isAliased = alias.kind == TokenKind::Identifier;
      }
      names.push_back(std::move(entry));
      if (!acceptPunctuator(",") && !isPunctuator("}")) {
        fail("expected ',' or '}' but found " + describe(current()));
      }
    }
    take();
    return names;
  }

  size_t parseRequest(Module &module, bool isTypeOnly) {
    if (current().kind != TokenKind::String) {
      fail("expected a file such as \"./name\" but found " + describe(current()));
    }
    Token token = take();
    ModuleRequest request;
    request.span = token.span;
    request.specifier = token.text;
    request.isTypeOnly = isTypeOnly;
    module.requests.push_back(std::move(request));
    endStatement();
    return module.requests.size() - 1;
  }

  void expectFrom() {
    if (!isWord("from")) {
      fail("expected 'from' but found " + describe(current()));
    }
    take();
  }

  void parseImport(Module &module) {
    Span span = take().span;
    if (isPunctuator("(") || isPunctuator(".")) {
      throw CompileError(span, "this kind of import is not supported yet");
    }
    if (current().kind == TokenKind::String) {
      parseRequest(module, false);
      return;
    }
    bool isTypeOnly = isTypeModifier();
    if (isTypeOnly) {
      take();
    }
    std::vector<Import> found;
    bool expectsMore = true;
    if (current().kind == TokenKind::Identifier) {
      Token name = take();
      found.push_back({name.span, "default", name.text, isTypeOnly, 0});
      expectsMore = acceptPunctuator(",");
    }
    if (expectsMore && acceptPunctuator("*")) {
      if (!isWord("as")) {
        fail("expected 'as' but found " + describe(current()));
      }
      take();
      Token name = expectIdentifier("a name");
      found.push_back({name.span, "*", name.text, isTypeOnly, 0});
    } else if (expectsMore) {
      for (const ModuleName &name : parseModuleNames()) {
        if (!name.isAliased) {
          throw CompileError(name.span, "'" + name.alias + "' is a reserved word, so it needs another name after 'as'");
        }
        found.push_back({name.span, name.name, name.alias, isTypeOnly || name.isTypeOnly, 0});
      }
    }
    expectFrom();
    size_t request = parseRequest(module, isTypeOnly);
    for (Import &entry : found) {
      entry.request = request;
      module.imports.push_back(std::move(entry));
    }
  }

  void parseExport(Module &module) {
    Span span = take().span;
    if (acceptKeyword("default")) {
      parseDefaultExport(module, span);
      return;
    }
    bool isTypeOnly = isWord("type") && isTypeModifier() && following().kind == TokenKind::Punctuator;
    if (isTypeOnly) {
      take();
    }
    if (isPunctuator("*")) {
      Export entry;
      entry.span = take().span;
      entry.name = "*";
      entry.local = "*";
      entry.isTypeOnly = isTypeOnly;
      if (isWord("as")) {
        take();
        entry.name = expectExportName().text;
      }
      expectFrom();
      entry.request = parseRequest(module, isTypeOnly);
      module.exports.push_back(std::move(entry));
      return;
    }
    if (isPunctuator("{")) {
      std::vector<ModuleName> names = parseModuleNames();
      std::optional<size_t> request;
      if (isWord("from")) {
        take();
        request = parseRequest(module, isTypeOnly);
      } else {
        endStatement();
      }
      for (const ModuleName &name : names) {
        module.exports.push_back({name.span, name.alias, name.name, isTypeOnly || name.isTypeOnly, request});
      }
      return;
    }
    static const std::unordered_set<std::string> keywords = {"let", "const", "var", "function", "class", "enum"};
    static const std::unordered_set<std::string> words = {"abstract", "interface", "type"};
    bool isDeclaration = (current().kind == TokenKind::Keyword && keywords.contains(current().text)) ||
                         (current().kind == TokenKind::Identifier && words.contains(current().text)) ||
                         startsAsyncFunction();
    if (!isDeclaration) {
      fail("expected a declaration after 'export' but found " + describe(current()));
    }
    module.statements.push_back(parseStatement());
    const Statement &statement = *module.statements.back();
    if (statement.kind == StatementKind::Variable) {
      for (const Declarator &declarator : static_cast<const VariableStatement &>(statement).declarators) {
        if (declarator.name[0] != '%') {
          module.exports.push_back({declarator.span, declarator.name, declarator.name, false, std::nullopt});
        }
      }
      return;
    }
    std::string name = declaredName(statement);
    if (name.empty()) {
      throw CompileError(span, "expected a declaration after 'export'");
    }
    module.exports.push_back({statement.span, name, name, false, std::nullopt});
  }

  static std::string declaredName(const Statement &statement) {
    switch (statement.kind) {
    case StatementKind::Function:
      return static_cast<const FunctionStatement &>(statement).name;
    case StatementKind::Class:
      return static_cast<const ClassStatement &>(statement).name;
    case StatementKind::TypeDeclaration:
      return static_cast<const TypeStatement &>(statement).name;
    case StatementKind::Enum:
      return static_cast<const EnumStatement &>(statement).name;
    default:
      return "";
    }
  }

  static bool declaresVariable(const Module &module, const std::string &name) {
    for (const StatementPointer &statement : module.statements) {
      if (statement->kind != StatementKind::Variable) {
        continue;
      }
      for (const Declarator &declarator : static_cast<const VariableStatement &>(*statement).declarators) {
        if (declarator.name == name) {
          return true;
        }
      }
    }
    return false;
  }

  void parseDefaultExport(Module &module, Span span) {
    bool isClass = isKeyword("class") || (isWord("abstract") && following().text == "class");
    bool isFunction = (isKeyword("function") && !isPunctuatorAt(index + 1, "(")) ||
                      (startsAsyncFunction() && !isPunctuatorAt(index + 2, "("));
    bool isInterface = isWord("interface") && following().kind == TokenKind::Identifier;
    if (isKeyword("class") && following().kind != TokenKind::Identifier) {
      fail("a class needs a name here");
    }
    if (isClass || isFunction || isInterface) {
      module.statements.push_back(parseStatement());
      const Statement &statement = *module.statements.back();
      module.exports.push_back({span, "default", declaredName(statement), false, std::nullopt});
      return;
    }
    bool isName = current().kind == TokenKind::Identifier && current().text != "undefined" &&
                  (isPunctuatorAt(index + 1, ";") || following().kind == TokenKind::End || following().newlineBefore);
    if (isName && !declaresVariable(module, current().text)) {
      module.exports.push_back({span, "default", take().text, false, std::nullopt});
      endStatement();
      return;
    }
    auto statement = std::make_unique<VariableStatement>(span, true);
    Declarator declarator;
    declarator.span = span;
    declarator.name = "default";
    declarator.initializer = parseAssignment();
    statement->declarators.push_back(std::move(declarator));
    endStatement();
    module.statements.push_back(std::move(statement));
    module.exports.push_back({span, "default", "default", false, std::nullopt});
  }

  StatementPointer parseKeywordStatement() {
    const Token &token = current();
    if (token.text == "import" || token.text == "export") {
      if (isPunctuatorAt(index + 1, "(") || isPunctuatorAt(index + 1, ".")) {
        fail("this kind of import is not supported yet");
      }
      fail("'" + token.text + "' is only allowed at the top level of a file");
    }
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
    if (token.text == "throw") {
      return parseThrow();
    }
    if (token.text == "try") {
      return parseTry();
    }
    if (token.text == "catch" || token.text == "finally") {
      fail("this '" + token.text + "' has no matching 'try'");
    }
    if (token.text == "else") {
      fail("this 'else' has no matching 'if'");
    }
    if (token.text == "true" || token.text == "false" || token.text == "this" || token.text == "super" ||
        token.text == "new" || token.text == "null" || token.text == "typeof" || token.text == "yield" ||
        token.text == "await" || token.text == "delete" || token.text == "void") {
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
    noteAssignment(*target);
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
      if (!entry.isRest && acceptPunctuator("=")) {
        entry.fallback = parseAssignment();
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

  ExpressionPointer orFallback(PatternEntry &entry, ExpressionPointer value, ExpressionPointer again) {
    if (!entry.fallback) {
      return value;
    }
    std::vector<ExpressionPointer> arguments;
    arguments.push_back(std::move(value));
    arguments.push_back(std::move(again));
    arguments.push_back(std::move(entry.fallback));
    return std::make_unique<CallExpression>(entry.span, std::make_unique<IdentifierExpression>(entry.span, "%default"), std::move(arguments));
  }

  ExpressionPointer itemOrFallback(PatternEntry &entry, const std::string &source, size_t position) {
    Span span = entry.span;
    auto item = std::make_unique<IndexExpression>(span, refer(span, source), numberOf(span, position));
    if (!entry.fallback) {
      return item;
    }
    std::vector<ExpressionPointer> arguments;
    arguments.push_back(std::move(item));
    arguments.push_back(std::make_unique<IndexExpression>(span, refer(span, source), numberOf(span, position)));
    arguments.push_back(std::move(entry.fallback));
    arguments.push_back(std::make_unique<MemberExpression>(span, refer(span, source), "length"));
    arguments.push_back(numberOf(span, position));
    return std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "%default"), std::move(arguments));
  }

  static void fillList(Pattern &pattern, Expression &value) {
    if (pattern.isObject || value.kind != ExpressionKind::Array || !isPlainList(value, 0)) {
      return;
    }
    std::vector<ExpressionPointer> &elements = static_cast<ArrayExpression &>(value).elements;
    while (elements.size() < pattern.entries.size() && pattern.entries[elements.size()].fallback) {
      elements.push_back(std::move(pattern.entries[elements.size()].fallback));
    }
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
    fillList(pattern, *value);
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
        auto part = std::make_unique<MemberExpression>(span, refer(span, source), entry.property);
        auto again = std::make_unique<MemberExpression>(span, refer(span, source), entry.property);
        bindPart(entry, orFallback(entry, std::move(part), std::move(again)), declarators);
      } else if (entry.isRest) {
        auto view = std::make_unique<MemberExpression>(span, refer(span, source), "view");
        std::vector<ExpressionPointer> arguments;
        arguments.push_back(numberOf(span, position));
        auto call = std::make_unique<CallExpression>(span, std::move(view), std::move(arguments));
        std::vector<ExpressionPointer> elements;
        elements.push_back(std::make_unique<SpreadExpression>(span, std::move(call)));
        bindPart(entry, std::make_unique<ArrayExpression>(span, std::move(elements)), declarators);
      } else {
        bindPart(entry, itemOrFallback(entry, source, position), declarators);
      }
    }
  }

  StatementPointer bindStatement(Pattern &pattern, const std::string &source, bool isConst) {
    auto statement = std::make_unique<VariableStatement>(pattern.span, isConst);
    bindPattern(pattern, refer(pattern.span, source), statement->declarators);
    return statement;
  }

  StatementPointer parseTypeDeclaration() {
    size_t start = index;
    bool isInterface = take().text == "interface";
    Token name = take();
    auto statement = std::make_unique<TypeStatement>(name.span);
    statement->name = name.text;
    statement->generic = parseTypeParameters();
    if (!isInterface) {
      expectPunctuator("=");
      statement->type = parseType();
      endStatement();
      finishBlueprint(statement->generic, start);
      return statement;
    }
    if (acceptKeyword("extends")) {
      do {
        statement->bases.push_back(parseTypeName());
      } while (acceptPunctuator(","));
    }
    statement->type = parseObjectType();
    finishBlueprint(statement->generic, start);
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
    size_t start = index;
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
    statement->generic = parseTypeParameters();
    if (acceptKeyword("extends")) {
      Token base = expectIdentifier("a class name");
      statement->baseName = base.text + parseQualifiers();
      statement->baseSpan = base.span;
      if (isPunctuator("<")) {
        statement->baseArguments = parseCallTypeArguments();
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
    if (!pendingOverloads.empty()) {
      throw CompileError(pendingOverloads.back()->span, "'" + pendingOverloads.back()->name + "' has no body");
    }
    take();
    finishBlueprint(statement->generic, start);
    return statement;
  }

  void parseClassMember(ClassStatement &statement) {
    size_t start = index;
    if (isWord("static") && isPunctuatorAt(index + 1, "{")) {
      fail("static blocks are not supported yet");
    }
    Modifiers flags = parseModifiers();
    bool isAsync = acceptAsync();
    bool isGenerator = acceptPunctuator("*");
    if (isPunctuator("@")) {
      fail("decorators are not supported yet");
    }
    std::string accessor;
    if (startsAccessor()) {
      accessor = take().text;
    }
    Token name = expectMemberName();
    if (name.text.starts_with("#")) {
      flags.access = Access::Private;
    }
    std::shared_ptr<Blueprint> generic = parseTypeParameters();
    if (generic && (flags.isAbstract || !accessor.empty() || name.text == "constructor")) {
      throw CompileError(name.span, "this kind of member cannot have type parameters");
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
      method->isGenerator = isGenerator;
      method->isAsync = isAsync;
      if (isAsync && (isConstructor || !accessor.empty())) {
        throw CompileError(name.span, "this kind of member cannot be 'async'");
      }
      parseFunctionRest(*method);
      if (!pendingOverloads.empty() && pendingOverloads[0]->name != method->name) {
        throw CompileError(pendingOverloads.back()->span, "'" + pendingOverloads[0]->name + "' has no body");
      }
      finishMethodBlueprint(generic, start);
      method->generic = generic;
      if (method->isSignature) {
        pendingOverloads.push_back(std::move(method));
        return;
      }
      attachOverloads(*method, std::exchange(pendingOverloads, {}));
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
    field.isOptional = acceptPunctuator("?");
    if (isPunctuator("!")) {
      fail("definite assignment is not supported yet");
    }
    if (acceptPunctuator(":")) {
      field.typeNode = parseType();
      if (field.isOptional) {
        field.typeNode = orUndefined(std::move(*field.typeNode));
      }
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
    bool isNamed = current().text == "defer" || current().text == "errdefer";
    if (current().kind != TokenKind::Identifier || !isNamed || following().newlineBefore) {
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
    Token keyword = take();
    auto statement = std::make_unique<DeferStatement>(keyword.span);
    statement->isForErrors = keyword.text == "errdefer";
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

  StatementPointer parseNative() {
    Span span = take().span;
    take();
    auto function = std::make_unique<FunctionStatement>(span);
    function->name = expectIdentifier("a function name").text;
    function->isNative = true;
    parseFunctionRest(*function);
    if (!function->isSignature || !function->returnTypeNode) {
      throw CompileError(span, "a declared function needs a return type and no body");
    }
    return function;
  }

  bool acceptAsync() {
    if (!isWord("async") || following().newlineBefore ||
        (following().kind == TokenKind::Punctuator && following().text != "*" && following().text != "[")) {
      return false;
    }
    take();
    if (isPunctuator("*") || (isKeyword("function") && isPunctuatorAt(index + 1, "*"))) {
      fail("async generators are not supported yet");
    }
    return true;
  }

  bool startsAsyncFunction() const {
    return isWord("async") && following().kind == TokenKind::Keyword && following().text == "function" &&
           !following().newlineBefore;
  }

  StatementPointer parseFunction() {
    size_t start = index;
    std::vector<std::unique_ptr<FunctionStatement>> overloads;
    while (true) {
      bool isAsync = acceptAsync();
      auto function = std::make_unique<FunctionStatement>(take().span);
      function->isAsync = isAsync;
      function->isGenerator = acceptPunctuator("*");
      Token name = expectIdentifier("a function name");
      function->name = name.text;
      function->nameSpan = name.span;
      function->generic = parseTypeParameters();
      parseFunctionRest(*function);
      if (!overloads.empty() && overloads[0]->name != function->name) {
        throw CompileError(overloads.back()->span, "'" + overloads[0]->name + "' has no body");
      }
      if (!function->isSignature) {
        attachOverloads(*function, std::move(overloads));
        finishBlueprint(function->generic, start);
        return function;
      }
      Span span = function->span;
      overloads.push_back(std::move(function));
      acceptKeyword("export");
      acceptKeyword("default");
      if (!isKeyword("function") && !startsAsyncFunction()) {
        throw CompileError(span, "'" + name.text + "' has no body");
      }
    }
  }

  static void attachOverloads(FunctionStatement &function, std::vector<std::unique_ptr<FunctionStatement>> overloads) {
    if (overloads.empty()) {
      return;
    }
    for (const std::unique_ptr<FunctionStatement> &overload : overloads) {
      if (overload->generic || function.generic) {
        throw CompileError(overload->span, "overloads with type parameters are not supported yet");
      }
      if (!overload->returnTypeNode && function.kind != FunctionKind::Constructor) {
        throw CompileError(overload->span, "this signature needs a return type");
      }
    }
    function.overloads = std::move(overloads);
  }

  void parseFunctionRest(FunctionStatement &function) {
    bool wasInGenerator = std::exchange(isInGenerator, function.isGenerator);
    parseFunctionParts(function);
    isInGenerator = wasInGenerator;
  }

  void parseFunctionParts(FunctionStatement &function) {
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
      if (function.kind == FunctionKind::Closure) {
        fail("expected '{' but found " + describe(current()));
      }
      endStatement();
      function.isSignature = true;
      function.body = std::make_unique<BlockStatement>(function.span);
      return;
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
      bool isOptional = !parameter.isRest && acceptPunctuator("?");
      if (acceptPunctuator(":")) {
        parameter.typeNode = parseType();
      }
      if (isOptional && parameter.typeNode) {
        parameter.typeNode = orUndefined(std::move(*parameter.typeNode));
        parameter.defaultValue = refer(parameter.span, "undefined");
      }
      if (isOptional && isPunctuator("=")) {
        fail("a parameter with a default value is already optional");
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

  bool startsAsyncArrow() {
    if (!isWord("async") || following().newlineBefore ||
        (following().kind != TokenKind::Identifier && !isPunctuatorAt(index + 1, "("))) {
      return false;
    }
    index++;
    bool isArrow = startsArrow();
    index--;
    return isArrow;
  }

  ExpressionPointer parseArrow(bool isAsync) {
    Span span = current().span;
    auto function = std::make_unique<FunctionStatement>(span);
    function->isAsync = isAsync;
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
    bool isAsync = acceptAsync();
    Span span = take().span;
    auto function = std::make_unique<FunctionStatement>(span);
    function->isAsync = isAsync;
    function->kind = FunctionKind::Closure;
    function->isGenerator = acceptPunctuator("*");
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
      } else if (isPunctuator("[") && !startsIteratorName()) {
        take();
        entry.key = parseAssignment();
        expectPunctuator("]");
        if (!acceptPunctuator(":")) {
          fail("expected ':' but found " + describe(current()));
        }
        entry.value = parseAssignment();
        if (entry.key->kind == ExpressionKind::String) {
          entry.name = static_cast<const StringExpression &>(*entry.key).value;
          entry.key = nullptr;
        } else {
              }
      } else {
        if (startsAccessor()) {
          fail("getters and setters need a class");
        }
        bool isAsync = acceptAsync();
        Token name = expectMemberName();
        entry.name = name.text;
        if (acceptPunctuator(":")) {
          entry.value = parseAssignment();
        } else if (isPunctuator("(")) {
          auto function = std::make_unique<FunctionStatement>(name.span);
          function->kind = FunctionKind::Closure;
          function->isAsync = isAsync;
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
    size_t start = assignments.size();
    statement->condition = parseCondition();
    statement->body = parseBody();
    statement->assigned = assignedSince(start);
    return statement;
  }

  StatementPointer parseDoWhile() {
    auto statement = std::make_unique<WhileStatement>(StatementKind::DoWhile, take().span);
    size_t start = assignments.size();
    statement->body = parseBody();
    if (!acceptKeyword("while")) {
      fail("expected 'while' but found " + describe(current()));
    }
    statement->condition = parseCondition();
    statement->assigned = assignedSince(start);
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
    size_t start = assignments.size();
    if (!isPunctuator(";")) {
      statement->condition = parseExpression();
    }
    expectPunctuator(";");
    if (!isPunctuator(")")) {
      statement->update = parseExpression();
    }
    expectPunctuator(")");
    statement->body = parseBody();
    statement->assigned = assignedSince(start);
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
      return isLoopWord(next);
    }
    const Token &word = tokens[index + 2];
    return following().kind == TokenKind::Identifier && isLoopWord(word);
  }

  static bool isLoopWord(const Token &token) {
    return (token.kind == TokenKind::Identifier && token.text == "of") ||
           (token.kind == TokenKind::Keyword && token.text == "in");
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
    bool isNames = take().text == "in";
    statement->iterable = parseAssignment();
    if (isNames) {
        Span source = statement->iterable->span;
      std::vector<ExpressionPointer> arguments;
      arguments.push_back(std::move(statement->iterable));
      statement->iterable = std::make_unique<CallExpression>(
          source, std::make_unique<IdentifierExpression>(source, "%names"), std::move(arguments));
    }
    expectPunctuator(")");
    size_t start = assignments.size();
    statement->body = parseBody();
    statement->assigned = assignedSince(start);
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

  StatementPointer parseThrow() {
    auto statement = std::make_unique<ThrowStatement>(take().span);
    if (current().newlineBefore || isPunctuator(";") || isPunctuator("}") || current().kind == TokenKind::End) {
      throw CompileError(statement->span, "'throw' needs an error on the same line");
    }
    statement->value = parseExpression();
    endStatement();
    return statement;
  }

  StatementPointer parseTry() {
    size_t start = assignments.size();
    auto statement = std::make_unique<TryStatement>(take().span);
    statement->body = parseBlock();
    if (acceptKeyword("catch")) {
      statement->nameSpan = current().span;
      statement->name = temporaryName();
      if (acceptPunctuator("(")) {
        if (isPunctuator("{") || isPunctuator("[")) {
          fail("destructuring an error here is not supported yet");
        }
        Token name = expectIdentifier("a name for the error");
        statement->nameSpan = name.span;
        statement->name = name.text;
        if (acceptPunctuator(":")) {
          statement->annotation = parseType();
        }
        expectPunctuator(")");
      }
      statement->handler = parseBlock();
    }
    if (acceptKeyword("finally")) {
      statement->finalizer = parseBlock();
    }
    if (!statement->handler && !statement->finalizer) {
      throw CompileError(statement->span, "'try' needs a 'catch' or a 'finally'");
    }
    statement->assigned = assignedSince(start);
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

  ExpressionPointer parseYield() {
    if (!isInGenerator) {
      fail("'yield' only works inside a generator, which starts with function*");
    }
    Span span = take().span;
    bool isDelegate = !current().newlineBefore && acceptPunctuator("*");
    static const std::unordered_set<std::string> endings = {")", "]", "}", ",", ";", ":"};
    bool ends = current().kind == TokenKind::End || current().newlineBefore ||
                (current().kind == TokenKind::Punctuator && endings.contains(current().text));
    ExpressionPointer operand;
    if (isDelegate || !ends) {
      operand = parseAssignment();
    } else {
      operand = std::make_unique<IdentifierExpression>(span, "undefined");
    }
    auto expression = std::make_unique<YieldExpression>(span, std::move(operand));
    expression->isDelegate = isDelegate;
    return expression;
  }

  ExpressionPointer parseAssignment() {
    if (isKeyword("yield")) {
      return parseYield();
    }
    bool isAsync = startsAsyncArrow();
    if (isAsync) {
      take();
    }
    if (isAsync || startsArrow()) {
      bool wasInGenerator = std::exchange(isInGenerator, false);
      ExpressionPointer arrow = parseArrow(isAsync);
      isInGenerator = wasInGenerator;
      return arrow;
    }
    ExpressionPointer target = parseConditional();
    const Token &token = current();
    if (token.kind != TokenKind::Punctuator) {
      return target;
    }
    std::optional<BinaryOperator> operation;
    std::optional<LogicalOperator> logical;
    if (token.text == "&&=" || token.text == "||=" || token.text == "??=") {
      logical = logicalOperators.at(token.text.substr(0, 2));
    } else if (compoundAssignments.contains(token.text)) {
      operation = binaryOperators.at(token.text.substr(0, token.text.size() - 1));
    } else if (token.text != "=") {
      return target;
    }
    if (operation || logical || !isPatternTarget(*target)) {
      requireAssignable(target);
    }
    noteAssignment(*target);
    Span span = take().span;
    ExpressionPointer value = parseAssignment();
    auto assign = std::make_unique<AssignExpression>(span, operation, std::move(target), std::move(value));
    assign->logical = logical;
    return assign;
  }

  static bool isLogical(const Expression &expression, bool isCoalesce) {
    if (expression.kind != ExpressionKind::Logical) {
      return false;
    }
    LogicalOperator operation = static_cast<const LogicalExpression &>(expression).operation;
    return (operation == LogicalOperator::Coalesce) == isCoalesce;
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
    bool isGrouped = isPunctuator("(");
    ExpressionPointer left = parseUnary();
    while (true) {
      const Token &token = current();
      bool isTest = token.kind == TokenKind::Keyword && (token.text == "in" || token.text == "instanceof");
      if (token.kind == TokenKind::Identifier && !token.newlineBefore &&
          (token.text == "as" || token.text == "satisfies")) {
        if (minimum > precedences.at("<")) {
          return left;
        }
        Token word = take();
        auto conversion = std::make_unique<AsExpression>(word.span, std::move(left));
        conversion->isSatisfies = word.text == "satisfies";
        if (!conversion->isSatisfies && acceptKeyword("const")) {
          conversion->isConst = true;
        } else {
          conversion->target = parseType();
        }
        left = std::move(conversion);
        isGrouped = false;
        continue;
      }
      if (token.kind != TokenKind::Punctuator && !isTest) {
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
      bool isRightGrouped = isPunctuator("(");
      ExpressionPointer right = parseBinary(next);
      if (isTest) {
        ExpressionKind kind = ExpressionKind::InstanceOf;
        if (operation.text == "in") {
          kind = ExpressionKind::In;
        }
        left = std::make_unique<TestExpression>(kind, operation.span, std::move(left), std::move(right));
      } else if (logicalOperators.contains(operation.text)) {
        bool isCoalesce = operation.text == "??";
        if ((!isGrouped && isLogical(*left, !isCoalesce)) || (!isRightGrouped && isLogical(*right, !isCoalesce))) {
          if (isCoalesce || isLogical(*left, true) || isLogical(*right, true)) {
            throw CompileError(operation.span, "add parentheses when mixing '??' with '&&' or '||'");
          }
        }
        left = std::make_unique<LogicalExpression>(operation.span, logicalOperators.at(operation.text),
                                                   std::move(left), std::move(right));
      } else {
        auto binary = std::make_unique<BinaryExpression>(operation.span, binaryOperators.at(operation.text),
                                                         std::move(left), std::move(right));
        binary->isLoose = operation.text == "==" || operation.text == "!=";
        left = std::move(binary);
      }
      isGrouped = false;
    }
  }

  ExpressionPointer parseUnary() {
    if (isKeyword("await")) {
      Span span = take().span;
      return std::make_unique<AwaitExpression>(span, parseUnary());
    }
    if (isKeyword("delete")) {
      Span span = take().span;
        std::vector<ExpressionPointer> arguments;
      arguments.push_back(parseUnary());
      return std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "%delete"),
                                              std::move(arguments));
    }
    if (isKeyword("void")) {
      Span span = take().span;
      if (current().kind == TokenKind::Number) {
        take();
        return refer(span, "undefined");
      }
      std::vector<ExpressionPointer> arguments;
      arguments.push_back(parseUnary());
      return std::make_unique<CallExpression>(span, std::make_unique<IdentifierExpression>(span, "%void"), std::move(arguments));
    }
    if (isKeyword("typeof")) {
      Span span = take().span;
      return std::make_unique<TypeOfExpression>(span, parseUnary());
    }
    if (isPunctuator("++") || isPunctuator("--")) {
      Token operation = take();
      ExpressionPointer target = parseUnary();
      requireAssignable(target);
      noteAssignment(*target);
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
    std::optional<Span> chain;
    while (current().kind == TokenKind::Punctuator) {
      bool isOptional = isPunctuator("?.");
      if (isOptional) {
        Span span = take().span;
        if (!chain) {
          chain = span;
        }
      }
      bool isName = isOptional && !isPunctuator("(") && !isPunctuator("[");
      std::vector<TypeNode> typeArguments;
      if (startsTypeArguments()) {
        typeArguments = parseCallTypeArguments();
      }
      if (isPunctuator("(")) {
        expression = parseCall(std::move(expression));
        static_cast<CallExpression &>(*expression).typeArguments = std::move(typeArguments);
        static_cast<CallExpression &>(*expression).isOptional = isOptional;
      } else if (isName || acceptPunctuator(".")) {
        Token property = current();
        if (property.kind != TokenKind::Identifier && property.kind != TokenKind::Keyword) {
          fail("expected a property name but found " + describe(property));
        }
        take();
        auto member = std::make_unique<MemberExpression>(property.span, std::move(expression), property.text);
        member->isOptional = isOptional;
        expression = std::move(member);
      } else if (isPunctuator("[")) {
        Span span = take().span;
        ExpressionPointer position = parseExpression();
        expectPunctuator("]");
        auto element = std::make_unique<IndexExpression>(span, std::move(expression), std::move(position));
        element->isOptional = isOptional;
        expression = std::move(element);
      } else if (isPunctuator("!") && !current().newlineBefore) {
        expression = std::make_unique<NonNullExpression>(take().span, std::move(expression));
      } else if ((isPunctuator("++") || isPunctuator("--")) && !current().newlineBefore) {
        if (chain) {
          throw CompileError(*chain, "an optional chain cannot be changed");
        }
        requireAssignable(expression);
        noteAssignment(*expression);
        Token operation = take();
        return std::make_unique<UpdateExpression>(operation.span, operation.text == "++", false,
                                                  std::move(expression));
      } else {
        break;
      }
    }
    while (current().kind == TokenKind::Template && current().startsTemplate) {
      expression = parseTagged(std::move(expression));
    }
    if (chain) {
      return std::make_unique<ChainExpression>(*chain, std::move(expression));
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

  static bool isRawTag(const Expression &tag) {
    if (tag.kind != ExpressionKind::Member) {
      return false;
    }
    const auto &member = static_cast<const MemberExpression &>(tag);
    return member.property == "raw" && member.object->kind == ExpressionKind::Identifier &&
           static_cast<const IdentifierExpression &>(*member.object).name == "String";
  }

  ExpressionPointer parseTagged(ExpressionPointer tag) {
    Span span = current().span;
    bool isRaw = isRawTag(*tag);
    auto line = std::make_unique<TemplateExpression>(span);
    std::vector<ExpressionPointer> texts;
    std::vector<ExpressionPointer> values;
    while (true) {
      Token chunk = take();
      if (isRaw && !chunk.flags.empty()) {
        line->parts.push_back(std::make_unique<StringExpression>(chunk.span, chunk.flags));
      }
      texts.push_back(std::make_unique<StringExpression>(chunk.span, chunk.text));
      if (chunk.endsTemplate) {
        break;
      }
      if (isRaw) {
        line->parts.push_back(parseExpression());
      } else {
        values.push_back(parseExpression());
      }
      if (current().kind != TokenKind::Template || current().startsTemplate) {
        fail("expected '}' but found " + describe(current()));
      }
    }
    if (isRaw) {
      return line;
    }
    values.insert(values.begin(), std::make_unique<ArrayExpression>(span, std::move(texts)));
    return std::make_unique<CallExpression>(span, std::move(tag), std::move(values));
  }

  ExpressionPointer parseTemplate() {
    if (current().endsTemplate) {
      Token text = take();
      return std::make_unique<StringExpression>(text.span, text.text);
    }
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

  ExpressionPointer parseRegularExpression() {
    Token token = take();
    hasPattern = true;
    TypeNode type;
    type.span = token.span;
    type.name = "RegExp";
    std::vector<ExpressionPointer> arguments;
    arguments.push_back(std::make_unique<StringExpression>(token.span, token.text));
    arguments.push_back(std::make_unique<StringExpression>(token.span, token.flags));
    auto expression = std::make_unique<NewExpression>(token.span, std::move(type), std::move(arguments));
    expression->isCached = true;
    return expression;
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
    if (token.kind == TokenKind::Pattern) {
      return parseRegularExpression();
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
    if (isKeyword("null")) {
      return std::make_unique<Expression>(ExpressionKind::Null, take().span);
    }
    if (isKeyword("this") || isKeyword("super")) {
      return refer(span, take().text);
    }
    if (isKeyword("function") || startsAsyncFunction()) {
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
    if (isPunctuator("<")) {
      fail("generic arrow functions are not supported yet, use a named function");
    }
    if (token.kind == TokenKind::Keyword) {
      fail("'" + token.text + "' is not supported yet");
    }
    fail("expected an expression but found " + describe(token));
  }
};

}

Module parse(const std::string &text, size_t file) {
  return Parser(tokenize(text, file)).run();
}

Module parseForeign(const std::string &text, size_t file, const std::string &name) {
  return Parser(tokenize(text, file)).runForeign(name);
}

}
