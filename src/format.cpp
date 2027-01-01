#include "format.hpp"

#include "lexer.hpp"
#include "parser.hpp"

#include <algorithm>
#include <stdexcept>
#include <unordered_set>

namespace trust {

namespace {

using Words = std::unordered_set<std::string>;

enum class Role {
  Plain,
  Comment,
  Prefix,
  Postfix,
  GenericOpen,
  GenericClose,
  Optional,
  Ternary,
  Colon,
  Star,
  MemberName,
};

struct Piece {
  Token token;
  std::string text;
  Role role = Role::Plain;
  size_t newlines = 0;
  bool hasSpace = false;
  bool isLineComment = false;
};

struct Bracket {
  size_t base = 0;
  size_t ternaries = 0;
  bool isSwitch = false;
  bool hasCase = false;
  bool isInCase = false;
  bool isBlock = true;
  bool isCondition = false;
  bool hasLine = false;
  bool isDeclaration = false;
};

const Words valueWords = {"this", "super", "null", "true", "false", "void"};
const Words modifiers = {"readonly", "static", "async", "get", "set", "private", "public", "protected", "abstract"};
const Words operators = {"=",  "+",  "-",  "*",   "/",   "%",   "**",  "==",  "!=",  "===", "!==", "<",    ">",
                         "<=", ">=", "&&", "||",  "??",  "&",   "|",   "^",   "<<",  ">>",  ">>>", "+=",   "-=",
                         "*=", "/=", "%=", "**=", "&&=", "||=", "??=", "&=",  "|=",  "^=",  "<<=", ">>=",  ">>>=",
                         "=>"};

class Formatter {
public:
  Formatter(const std::string &text, const std::vector<Token> &tokens) : source(text) {
    size_t end = 0;
    for (const Token &token : tokens) {
      addTrivia(end, token.span.offset);
      Piece piece = pending;
      pending = {};
      piece.token = token;
      piece.text = source.substr(token.span.offset, token.end - token.span.offset);
      pieces.push_back(std::move(piece));
      end = token.end;
    }
  }

  std::string run() {
    findRoles();
    brackets.assign(1, {});
    for (size_t index = 0; index + 1 < pieces.size(); index++) {
      write(index);
    }
    if (!output.empty()) {
      output += '\n';
    }
    return output;
  }

private:
  const std::string &source;
  std::vector<Piece> pieces;
  Piece pending;
  std::vector<Bracket> brackets;
  std::string output;
  size_t lineIndent = 0;

  void addTrivia(size_t position, size_t end) {
    while (position < end) {
      char character = source[position];
      if (character == '\n') {
        pending.newlines++;
        position++;
        continue;
      }
      bool isLine = source.compare(position, 2, "//") == 0 || source.compare(position, 2, "#!") == 0;
      if (!isLine && source.compare(position, 2, "/*") != 0) {
        pending.hasSpace = true;
        position++;
        continue;
      }
      size_t stop = end;
      if (isLine) {
        stop = std::min(end, source.find('\n', position));
      } else {
        stop = source.find("*/", position) + 2;
      }
      pending.text = source.substr(position, stop - position);
      if (isLine) {
        pending.text.erase(pending.text.find_last_not_of(" \t\r") + 1);
      }
      pending.isLineComment = isLine;
      pending.role = Role::Comment;
      pieces.push_back(std::move(pending));
      pending = {};
      position = stop;
    }
  }

  static bool is(const Piece &piece, const char *text) {
    return piece.role != Role::Comment && piece.token.kind == TokenKind::Punctuator && piece.token.text == text;
  }

  static bool isOneOf(const Piece &piece, const Words &words) {
    return piece.role != Role::Comment && piece.token.kind == TokenKind::Punctuator && words.contains(piece.token.text);
  }

  static bool isWord(const Piece &piece) {
    return piece.role != Role::Comment &&
           (piece.token.kind == TokenKind::Identifier || piece.token.kind == TokenKind::Keyword);
  }

  static bool isWord(const Piece &piece, const char *text) {
    return isWord(piece) && piece.token.text == text;
  }

  static bool isOpening(const Piece &piece) {
    if (piece.role == Role::Comment) {
      return false;
    }
    if (piece.token.kind == TokenKind::Template) {
      return !piece.token.endsTemplate;
    }
    return is(piece, "(") || is(piece, "[") || is(piece, "{");
  }

  static bool isClosing(const Piece &piece) {
    if (piece.role == Role::Comment) {
      return false;
    }
    if (piece.token.kind == TokenKind::Template) {
      return !piece.token.startsTemplate;
    }
    return is(piece, ")") || is(piece, "]") || is(piece, "}");
  }

  const Piece *before(size_t index) const {
    while (index > 0) {
      index--;
      if (pieces[index].role != Role::Comment) {
        return &pieces[index];
      }
    }
    return nullptr;
  }

  const Piece &after(size_t index) const {
    do {
      index++;
    } while (pieces[index].role == Role::Comment);
    return pieces[index];
  }

  bool endsValue(const Piece *piece) const {
    if (piece == nullptr) {
      return false;
    }
    switch (piece->token.kind) {
    case TokenKind::Keyword: {
      const Piece *dot = before(static_cast<size_t>(piece - pieces.data()));
      bool isMember = dot != nullptr && (is(*dot, ".") || is(*dot, "?."));
      return isMember || piece->role == Role::MemberName || valueWords.contains(piece->token.text);
    }
    case TokenKind::Template:
      return piece->token.endsTemplate;
    case TokenKind::Punctuator:
      return piece->role == Role::Postfix || piece->role == Role::GenericClose || is(*piece, ")") || is(*piece, "]") ||
             is(*piece, "}");
    case TokenKind::End:
      return false;
    default:
      return !isContextual(*piece);
    }
  }

  bool isContextual(const Piece &piece) const {
    if (piece.role == Role::MemberName || !isWord(piece)) {
      return false;
    }
    size_t index = static_cast<size_t>(&piece - pieces.data());
    const Piece *previous = before(index);
    if (previous != nullptr && (is(*previous, ".") || is(*previous, "?."))) {
      return false;
    }
    const std::string &text = piece.token.text;
    if (text == "async") {
      return true;
    }
    return (text == "as" || text == "of" || text == "is") && piece.newlines == 0 && previous != nullptr &&
           endsValue(previous);
  }

  bool endsLabel(const Piece &piece) const {
    if (!is(piece, ":") || !brackets.back().isBlock || brackets.back().ternaries > 0) {
      return false;
    }
    const Piece *name = before(static_cast<size_t>(&piece - pieces.data()));
    if (brackets.back().isSwitch || name == nullptr) {
      return true;
    }
    const Piece *previous = before(static_cast<size_t>(name - pieces.data()));
    return previous == nullptr || name->newlines > 0 || is(*previous, "{") || is(*previous, "}") || is(*previous, ";");
  }

  size_t findGenericEnd(size_t start) const {
    static const Words allowed = {">=", ">>=", ">>>=", "<", ">", ">>", ">>>", ",", "[", "]", "|", "{",  "}", ":",  ";",
                                  "(", ")", ".",  "=>",  "?", "-", "&", "=", "...", "!"};
    static const Words words = {"void", "null", "true", "false", "extends", "typeof", "this", "in"};
    static const Words joining = {"extends", "readonly", "keyof", "infer", "typeof", "in", "is"};
    int depth = 0;
    std::vector<size_t> nested;
    const Piece *previous = nullptr;
    for (size_t index = start; index < pieces.size(); index++) {
      const Piece &piece = pieces[index];
      if (piece.role == Role::Comment) {
        continue;
      }
      TokenKind kind = piece.token.kind;
      const std::string &text = piece.token.text;
      if (kind == TokenKind::End || kind == TokenKind::Template || kind == TokenKind::Pattern ||
          (kind == TokenKind::Keyword && !words.contains(text)) ||
          (kind == TokenKind::Punctuator && !allowed.contains(text))) {
        return 0;
      }
      if (kind != TokenKind::Punctuator) {
        bool isJoined = previous == nullptr || previous->token.kind == TokenKind::Punctuator ||
                        joining.contains(text) || joining.contains(previous->token.text);
        if (!isJoined && nested.empty()) {
          return 0;
        }
      } else if (text == "(" || text == "[" || text == "{") {
        nested.push_back(index);
      } else if (text == ")" || text == "]" || text == "}") {
        if (nested.empty()) {
          return 0;
        }
        nested.pop_back();
      } else if (text == ";" && nested.empty()) {
        return 0;
      } else if (text == "<") {
        depth++;
      } else if (text[0] == '>') {
        depth -= static_cast<int>(std::count(text.begin(), text.end(), '>'));
      }
      if (depth < 0) {
        return 0;
      }
      if (depth == 0) {
        if (!nested.empty()) {
          return 0;
        }
        const Piece &next = after(index);
        bool startsValue = next.token.kind == TokenKind::Identifier || next.token.kind == TokenKind::Number ||
                           next.token.kind == TokenKind::String || next.token.kind == TokenKind::Template;
        if (startsValue && next.newlines == 0 && next.token.text != "implements") {
          return 0;
        }
        return index;
      }
      previous = &piece;
    }
    return 0;
  }

  void findRoles() {
    brackets.assign(1, {});
    bool opensMembers = false;
    bool opensSwitch = false;
    for (size_t index = 0; index < pieces.size(); index++) {
      Piece &piece = pieces[index];
      if (piece.role == Role::Comment || piece.role == Role::GenericOpen || piece.role == Role::GenericClose) {
        continue;
      }
      const Piece *previous = before(index);
      const std::string &text = piece.token.text;
      bool isMember = previous != nullptr && (is(*previous, ".") || is(*previous, "?."));
      if (isClosing(piece) && brackets.size() > 1) {
        brackets.pop_back();
      }
      if (isOpening(piece)) {
        Bracket bracket;
        if (is(piece, "{")) {
          bool startsBlock = previous == nullptr || endsValue(previous) || isWord(*previous) || is(*previous, "=>") ||
                             is(*previous, "{") || is(*previous, ";") || endsLabel(*previous);
          bracket.isBlock = startsBlock && !opensMembers && !(previous != nullptr && isWord(*previous, "return"));
          bracket.isSwitch = opensSwitch;
          if (previous == nullptr || endsValue(previous)) {
            opensMembers = false;
            opensSwitch = false;
          }
        }
        brackets.push_back(bracket);
        continue;
      }
      Bracket &bracket = brackets.back();
      if (isWord(piece) && !isMember) {
        const Piece &next = after(index);
        bool startsMember = !bracket.isBlock && brackets.size() > 1 && previous != nullptr &&
                            (piece.newlines > 0 || is(*previous, "{") || is(*previous, ",") || is(*previous, ";") ||
                             is(*previous, "}") || is(*previous, "*") ||
                             (previous->token.kind == TokenKind::Identifier && modifiers.contains(previous->token.text)));
        if (startsMember && (is(next, "(") || is(next, "<") || is(next, ":") || is(next, "?") || is(next, ","))) {
          piece.role = Role::MemberName;
        } else if (text == "class" || text == "enum" ||
                   (text == "interface" && next.token.kind == TokenKind::Identifier)) {
          opensMembers = true;
        } else if (text == "switch") {
          opensSwitch = true;
        } else if (bracket.isSwitch && (text == "case" || text == "default")) {
          bracket.hasCase = true;
          bracket.isInCase = true;
        }
        continue;
      }
      if (piece.token.kind != TokenKind::Punctuator) {
        continue;
      }
      if (text == "<") {
        bool isPossible = previous == nullptr || isWord(*previous) || !endsValue(previous);
        size_t end = 0;
        if (isPossible) {
          end = findGenericEnd(index);
        }
        if (end != 0) {
          markGenerics(index, end);
        }
      } else if (text == "++" || text == "--" || text == "!") {
        piece.role = Role::Prefix;
        if (endsValue(previous) && piece.newlines == 0) {
          piece.role = Role::Postfix;
        }
      } else if (text == "~" || text == "..." || text == "@" || text == "#") {
        piece.role = Role::Prefix;
      } else if (text == "+" || text == "-") {
        if (!endsValue(previous)) {
          piece.role = Role::Prefix;
        }
      } else if (text == "*") {
        const Piece &next = after(index);
        if (isWord(next, "as") || isWord(next, "from")) {
          continue;
        }
        if (previous != nullptr && (isWord(*previous, "function") || isWord(*previous, "yield"))) {
          piece.role = Role::Star;
        } else if (!endsValue(previous) || is(*previous, "}") || (!bracket.isBlock && piece.newlines > 0)) {
          piece.role = Role::Prefix;
        }
      } else if (text == "?") {
        const Piece &next = after(index);
        bool isMethod = previous != nullptr && previous->role == Role::MemberName && is(next, "(");
        bool isOptional = is(next, ":") || is(next, ",") || is(next, ")") || is(next, "]") || is(next, "}") ||
                          is(next, ">") || is(next, ";");
        if (isOptional || isMethod) {
          piece.role = Role::Optional;
        } else {
          piece.role = Role::Ternary;
          bracket.ternaries++;
        }
      } else if (text == ":") {
        piece.role = Role::Colon;
        if (bracket.ternaries > 0) {
          bracket.ternaries--;
          piece.role = Role::Ternary;
        } else {
          bracket.isInCase = false;
        }
      } else if (text == ";") {
        opensMembers = false;
        bracket.ternaries = 0;
      }
    }
  }

  void markGenerics(size_t start, size_t end) {
    for (size_t index = start; index <= end; index++) {
      if (is(pieces[index], "<")) {
        pieces[index].role = Role::GenericOpen;
      } else if (pieces[index].token.kind == TokenKind::Punctuator && pieces[index].token.text[0] == '>') {
        pieces[index].role = Role::GenericClose;
      }
    }
  }

  bool needsSpace(const Piece &left, const Piece &right) const {
    if (left.role == Role::Comment || right.role == Role::Comment) {
      return right.hasSpace || right.isLineComment;
    }
    if (left.token.kind == TokenKind::Template && !left.token.endsTemplate) {
      return false;
    }
    if (right.token.kind == TokenKind::Template && !right.token.startsTemplate) {
      return false;
    }
    if (is(right, ".") && left.token.kind == TokenKind::Number) {
      return right.hasSpace;
    }
    if (is(left, ";") || (is(left, ",") && is(right, ","))) {
      return right.hasSpace || !(is(right, ";") || is(right, ")"));
    }
    if (is(right, ",") || is(right, ";") || is(right, ")") || is(right, "]") || is(right, ".") || is(right, "?.") ||
        is(left, "(") || is(left, "[") || is(left, ".") || is(left, "?.")) {
      return false;
    }
    if (is(left, "{") && is(right, "}")) {
      return false;
    }
    if (left.role == Role::Prefix) {
      return is(right, left.token.text.substr(0, 1).c_str()) && (is(left, "+") || is(left, "-"));
    }
    if (right.role == Role::Postfix || right.role == Role::Optional || right.role == Role::Colon ||
        right.role == Role::GenericClose || right.role == Role::Star || left.role == Role::GenericOpen) {
      return false;
    }
    bool followsValue = endsValue(&left);
    if (right.role == Role::GenericOpen) {
      return !followsValue && !isWord(left, "function") && !isWord(left, "new");
    }
    bool isModified = isWord(left) && !isWord(left, "async") && left.role != Role::MemberName && modifiers.contains(left.token.text);
    if (isModified && (is(right, "(") || is(right, "["))) {
      return right.hasSpace;
    }
    if (is(right, "(")) {
      return !followsValue && left.role != Role::Optional && !isWord(left, "import");
    }
    if (is(right, "[")) {
      return !followsValue;
    }
    return true;
  }

  bool isContinuation(size_t index, const Bracket &bracket) const {
    const Piece *previous = before(index);
    const Piece &piece = pieces[index];
    if (previous == nullptr) {
      return false;
    }
    if (bracket.isCondition || (brackets.size() > 1 && !bracket.hasLine)) {
      return false;
    }
    bool isOperator = piece.role == Role::Plain && isOneOf(piece, operators);
    if (isOperator || piece.role == Role::Ternary || is(piece, ".") || is(piece, "?.") || isWord(piece, "extends") ||
        isWord(piece, "implements")) {
      return true;
    }
    if (is(*previous, ",")) {
      return bracket.isDeclaration;
    }
    bool isOpen = previous->role == Role::Plain && isOneOf(*previous, operators);
    return isOpen || previous->role == Role::Ternary || (previous->role == Role::Colon && !bracket.hasCase);
  }

  size_t findIndent(size_t index) {
    size_t target = index;
    while (pieces[target].role == Role::Comment) {
      target++;
    }
    Bracket &bracket = brackets.back();
    const Piece &piece = pieces[target];
    if (target == index && isClosing(piece) && brackets.size() > 1) {
      return bracket.base;
    }
    size_t indent = bracket.base;
    if (brackets.size() > 1) {
      indent++;
    }
    if (bracket.isSwitch) {
      bool isLabel = (isWord(piece, "case") || isWord(piece, "default")) && piece.role == Role::Plain;
      if (!isLabel && bracket.hasCase && !isClosing(piece)) {
        indent++;
      }
    }
    if (piece.token.kind != TokenKind::End && !isClosing(piece) && isContinuation(target, bracket)) {
      return indent + 1;
    }
    bracket.hasLine = true;
    if (target == index) {
      bracket.isDeclaration = isWord(piece, "const") || isWord(piece, "let") || isWord(piece, "var") ||
                              (isWord(piece, "export") && !is(after(target), "{"));
    }
    return indent;
  }

  void startLine(size_t index) {
    const Piece &piece = pieces[index];
    bool isFirst = output.empty();
    size_t indent = findIndent(index);
    if (!isFirst) {
      output += '\n';
      const Piece &previous = pieces[index - 1];
      bool isEdge = isOpening(previous) || isClosing(piece);
      if (piece.newlines > 1 && !isEdge) {
        output += '\n';
      }
    }
    lineIndent = indent;
    if (indent > 0 && (isWord(piece, "extends") || isWord(piece, "implements"))) {
      lineIndent--;
    }
    output.append(indent * 2, ' ');
  }

  void writeComment(const std::string &text) {
    size_t start = 0;
    while (true) {
      size_t stop = text.find('\n', start);
      std::string line = text.substr(start, stop - start);
      if (start > 0) {
        size_t first = line.find_first_not_of(" \t");
        if (first != std::string::npos && line[first] == '*') {
          line = std::string(lineIndent * 2 + 1, ' ') + line.substr(first);
        }
      }
      if (stop == std::string::npos) {
        output += line;
        return;
      }
      line.erase(line.find_last_not_of(" \t\r") + 1);
      output += line + "\n";
      start = stop + 1;
    }
  }

  void write(size_t index) {
    const Piece &piece = pieces[index];
    if (index == 0 || piece.newlines > 0) {
      startLine(index);
    } else if (needsSpace(pieces[index - 1], piece)) {
      output += ' ';
    }
    if (piece.role == Role::Comment) {
      writeComment(piece.text);
      return;
    }
    if (isClosing(piece) && brackets.size() > 1) {
      lineIndent = std::min(lineIndent, brackets.back().base);
      brackets.pop_back();
    }
    output += piece.text;
    if (brackets.back().isSwitch && piece.role == Role::Plain && (isWord(piece, "case") || isWord(piece, "default"))) {
      brackets.back().hasCase = true;
    }
    if (isOpening(piece)) {
      Bracket bracket;
      bracket.base = lineIndent;
      const Piece *previous = before(index);
      if (is(piece, "(") && previous != nullptr && previous->token.kind == TokenKind::Keyword) {
        const std::string &word = previous->token.text;
        bracket.isCondition = word == "if" || word == "while" || word == "for" || word == "switch";
      }
      bracket.isSwitch = is(piece, "{") && opensSwitch(index);
      brackets.push_back(bracket);
    }
  }

  bool opensSwitch(size_t index) const {
    const Piece *previous = before(index);
    if (previous == nullptr || !is(*previous, ")")) {
      return false;
    }
    size_t position = static_cast<size_t>(previous - pieces.data());
    int depth = 0;
    while (true) {
      if (isClosing(pieces[position])) {
        depth++;
      }
      if (isOpening(pieces[position])) {
        depth--;
      }
      if (depth == 0 || position == 0) {
        break;
      }
      position--;
    }
    const Piece *word = before(position);
    return word != nullptr && isWord(*word, "switch") && word->role == Role::Plain;
  }
};

std::string withWindowsLines(const std::string &text) {
  std::string result;
  for (size_t index = 0; index < text.size(); index++) {
    if (text[index] == '\n' && (index == 0 || text[index - 1] != '\r')) {
      result += '\r';
    }
    result += text[index];
  }
  return result;
}

bool isSame(const std::string &left, const std::vector<Token> &first, const std::string &right,
            const std::vector<Token> &second) {
  return std::equal(first.begin(), first.end(), second.begin(), second.end(), [&](const Token &a, const Token &b) {
    bool isEdge = &a == first.data() || a.kind == TokenKind::End;
    return a.kind == b.kind && (isEdge || a.newlineBefore == b.newlineBefore) &&
           left.substr(a.span.offset, a.end - a.span.offset) == right.substr(b.span.offset, b.end - b.span.offset);
  });
}

}

std::string formatSource(const std::string &text, size_t file) {
  std::vector<Token> tokens = tokenize(text, file);
  parse(text, file);
  std::string result = Formatter(text, tokens).run();
  size_t firstLine = text.find('\n');
  if (firstLine != std::string::npos && firstLine > 0 && text[firstLine - 1] == '\r') {
    result = withWindowsLines(result);
  }
  if (!isSame(text, tokens, result, tokenize(result, file))) {
    throw std::runtime_error("the formatter would change what this file means, please report this");
  }
  return result;
}

}
