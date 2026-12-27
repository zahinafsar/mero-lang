#include "parser.hpp"

#include "lexer.hpp"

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
    "type", "interface", "namespace", "module", "declare", "abstract", "async", "errdefer",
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
    if (isPunctuator("{") || isPunctuator("[")) {
      fail("destructuring is not supported yet");
    }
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
    node.span = token.span;
    node.length = static_cast<uint64_t>(token.number.integer);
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

  TypeNode parseType() {
    TypeNode node = parseTypeName();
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
      if (declarationWords.contains(token.text) && startsDeclaration && following().text != "in" &&
          following().text != "instanceof") {
        fail("'" + token.text + "' is not supported yet");
      }
      if (following().kind == TokenKind::Punctuator && following().text == ":") {
        fail("labels are not supported yet");
      }
    }
    return parseExpressionStatement();
  }

  StatementPointer parseKeywordStatement() {
    const Token &token = current();
    if (token.text == "let" || token.text == "const") {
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
    if (token.text == "true" || token.text == "false") {
      return parseExpressionStatement();
    }
    fail("'" + token.text + "' is not supported yet");
  }

  StatementPointer parseExpressionStatement() {
    Span span = current().span;
    auto statement = std::make_unique<ExpressionStatement>(span, parseExpression());
    endStatement();
    return statement;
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
    if (isKeyword("let") || isKeyword("const") || isKeyword("function") || isDefer() || isUsing()) {
      fail("a declaration here must be inside a block");
    }
    return parseStatement();
  }

  std::unique_ptr<VariableStatement> parseVariables() {
    Token keyword = take();
    auto statement = std::make_unique<VariableStatement>(keyword.span, keyword.text != "let");
    statement->isUsing = keyword.text == "using";
    if (isKeyword("enum")) {
      fail("'enum' is not supported yet");
    }
    do {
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
      } else {
        throw CompileError(name.span, "variables without an initial value are not supported yet");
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
    expectPunctuator("(");
    while (!isPunctuator(")")) {
      if (isPunctuator("...")) {
        fail("rest parameters are not supported yet");
      }
      Parameter parameter;
      Token name = expectIdentifier("a parameter name");
      parameter.span = name.span;
      parameter.name = name.text;
      if (isPunctuator("?")) {
        fail("optional parameters are not supported yet");
      }
      if (!acceptPunctuator(":")) {
        throw CompileError(name.span, "parameter '" + name.text + "' needs a type");
      }
      parameter.typeNode = parseType();
      if (isPunctuator("=")) {
        fail("default parameters are not supported yet");
      }
      function->parameters.push_back(std::move(parameter));
      if (!acceptPunctuator(",")) {
        break;
      }
    }
    expectPunctuator(")");
    if (acceptPunctuator(":")) {
      function->returnTypeNode = parseType();
    }
    if (!isPunctuator("{")) {
      fail("function overloads are not supported yet");
    }
    function->body = parseBlock();
    return function;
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
      if (isKeyword("let") || isKeyword("const")) {
        statement->initializer = parseVariables();
      } else if (isKeyword("var")) {
        fail("'var' is not supported yet");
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
    if ((!isKeyword("let") && !isKeyword("const")) || index + 2 >= tokens.size()) {
      return false;
    }
    const Token &word = tokens[index + 2];
    return following().kind == TokenKind::Identifier && word.kind == TokenKind::Identifier && word.text == "of";
  }

  StatementPointer parseForOf(Span span) {
    auto statement = std::make_unique<ForOfStatement>(span);
    statement->isConst = take().text == "const";
    Token name = take();
    statement->nameSpan = name.span;
    statement->name = name.text;
    take();
    statement->iterable = parseAssignment();
    expectPunctuator(")");
    statement->body = parseBody();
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
    if (current().kind == TokenKind::Identifier && !current().newlineBefore) {
      fail("labels are not supported yet");
    }
    endStatement();
    StatementKind kind = StatementKind::Continue;
    if (keyword.text == "break") {
      kind = StatementKind::Break;
    }
    return std::make_unique<Statement>(kind, keyword.span);
  }

  ExpressionPointer parseExpression() {
    ExpressionPointer expression = parseAssignment();
    if (isPunctuator(",")) {
      fail("the comma operator is not supported yet");
    }
    return expression;
  }

  static void requireAssignable(const ExpressionPointer &target) {
    if (target->kind == ExpressionKind::Member) {
      throw CompileError(target->span, "assigning to a property is not supported yet");
    }
    if (target->kind != ExpressionKind::Identifier && target->kind != ExpressionKind::Index) {
      throw CompileError(target->span, "this cannot be assigned to");
    }
  }

  ExpressionPointer parseAssignment() {
    ExpressionPointer target = parseConditional();
    const Token &token = current();
    if (token.kind != TokenKind::Punctuator) {
      return target;
    }
    if (token.text == "&&=" || token.text == "||=" || token.text == "??=") {
      fail("'" + token.text + "' is not supported yet");
    }
    if (token.text == "=>") {
      fail("arrow functions are not supported yet");
    }
    std::optional<BinaryOperator> operation;
    if (compoundAssignments.contains(token.text)) {
      operation = binaryOperators.at(token.text.substr(0, token.text.size() - 1));
    } else if (token.text != "=") {
      return target;
    }
    requireAssignable(target);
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
      if (isPunctuator("...")) {
        fail("spread arguments are not supported yet");
      }
      arguments.push_back(parseAssignment());
      if (!acceptPunctuator(",")) {
        break;
      }
    }
    expectPunctuator(")");
    return arguments;
  }

  ExpressionPointer parseArray() {
    Span span = take().span;
    std::vector<ExpressionPointer> elements;
    while (!isPunctuator("]")) {
      if (isPunctuator("...")) {
        fail("spread elements are not supported yet");
      }
      if (isPunctuator(",")) {
        fail("empty array slots are not supported");
      }
      elements.push_back(parseAssignment());
      if (!acceptPunctuator(",")) {
        break;
      }
    }
    expectPunctuator("]");
    return std::make_unique<ArrayExpression>(span, std::move(elements));
  }

  ExpressionPointer parseNew() {
    bool isArray = following().kind == TokenKind::Identifier &&
                   (following().text == "Array" || following().text == "FixedArray");
    if (!isArray) {
      fail("'new' is not supported yet");
    }
    Span span = take().span;
    TypeNode type = parseTypeName();
    return std::make_unique<NewExpression>(span, std::move(type), parseArguments());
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
    if (acceptPunctuator("(")) {
      if (isPunctuator(")")) {
        fail("arrow functions are not supported yet");
      }
      ExpressionPointer expression = parseExpression();
      if (isPunctuator(":")) {
        fail("arrow functions are not supported yet");
      }
      expectPunctuator(")");
      return expression;
    }
    if (isPunctuator("[")) {
      return parseArray();
    }
    if (isPunctuator("{")) {
      fail("objects are not supported yet");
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
