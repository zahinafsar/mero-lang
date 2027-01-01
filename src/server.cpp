#include "server.hpp"

#include "checker.hpp"
#include "format.hpp"
#include "lexer.hpp"
#include "library.hpp"
#include "modules.hpp"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

#include <llvm/Support/JSON.h>
#include <llvm/Support/raw_ostream.h>

namespace trust {

namespace {

namespace fs = std::filesystem;
namespace json = llvm::json;

const char *const words[] = {
    "async",    "await",  "break",  "case",      "catch",  "class",    "const",  "continue", "default",
    "defer",    "do",     "else",   "enum",      "export", "extends",  "false",  "finally",  "for",
    "function", "if",     "import", "interface", "let",    "new",      "null",   "return",   "super",
    "switch",   "this",   "throw",  "true",      "try",    "type",     "typeof", "undefined", "using",
    "while",    "yield",
};

struct Problem {
  size_t offset = 0;
  std::string message;
  bool isWarning = false;

  bool operator<(const Problem &other) const {
    return std::tie(offset, message, isWarning) < std::tie(other.offset, other.message, other.isWarning);
  }
};

struct Place {
  fs::path path;
  size_t offset = 0;

  auto operator<=>(const Place &) const = default;
};

struct Mention {
  Place target;
  std::string name;
  std::string detail;
};

struct File {
  std::string text;
  std::multimap<size_t, Mention> mentions;
  std::set<Problem> problems;
};

struct Analysis {
  std::map<fs::path, File> files;
  std::vector<Completion> completions;
  bool isParsed = true;
};

struct Edit {
  size_t offset = 0;
  size_t length = 0;
  std::string text;
};

class Refusal : public std::runtime_error {
public:
  using std::runtime_error::runtime_error;
};

bool isNamePart(char character) {
  unsigned char byte = static_cast<unsigned char>(character);
  return std::isalnum(byte) || character == '_' || character == '$' || byte >= 0x80;
}

size_t nameLength(const std::string &text, size_t offset) {
  size_t end = offset;
  while (end < text.size() && isNamePart(text[end])) {
    end++;
  }
  return end - offset;
}

fs::path pathOf(llvm::StringRef uri) {
  uri.consume_front("file://");
  std::string path;
  for (size_t index = 0; index < uri.size(); index++) {
    unsigned code = 0;
    if (uri[index] == '%' && !uri.substr(index + 1, 2).getAsInteger(16, code)) {
      path += static_cast<char>(code);
      index += 2;
    } else {
      path += uri[index];
    }
  }
  if (path.size() > 2 && path[0] == '/' && path[2] == ':') {
    path.erase(0, 1);
  }
  std::error_code ignored;
  return fs::weakly_canonical(fs::path(path), ignored);
}

std::string uriOf(const fs::path &path) {
  static const char *digits = "0123456789ABCDEF";
  std::string shown = path.generic_string();
  std::string uri = "file://";
  if (!shown.starts_with("/")) {
    uri += '/';
  }
  for (char character : shown) {
    unsigned char byte = static_cast<unsigned char>(character);
    if (std::isalnum(byte) || std::string_view("/-_.~").find(character) != std::string_view::npos) {
      uri += character;
    } else {
      uri += {'%', digits[byte >> 4], digits[byte & 15]};
    }
  }
  return uri;
}

size_t sizeAt(const std::string &text, size_t offset) {
  unsigned char byte = static_cast<unsigned char>(text[offset]);
  size_t size = 1;
  if (byte >= 0xF0) {
    size = 4;
  } else if (byte >= 0xE0) {
    size = 3;
  } else if (byte >= 0xC0) {
    size = 2;
  }
  return std::min(size, text.size() - offset);
}

int64_t unitsOf(size_t size) {
  if (size == 4) {
    return 2;
  }
  return 1;
}

json::Object positionAt(const std::string &text, size_t offset) {
  offset = std::min(offset, text.size());
  int64_t line = std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(offset), '\n');
  size_t start = 0;
  if (offset > 0) {
    start = text.rfind('\n', offset - 1) + 1;
  }
  int64_t column = 0;
  while (start < offset) {
    size_t size = sizeAt(text, start);
    column += unitsOf(size);
    start += size;
  }
  return json::Object{{"line", line}, {"character", column}};
}

json::Object rangeAt(const std::string &text, size_t offset, size_t length) {
  return json::Object{{"start", positionAt(text, offset)}, {"end", positionAt(text, offset + length)}};
}

size_t offsetAt(const std::string &text, const json::Object &position) {
  size_t offset = 0;
  for (int64_t line = position.getInteger("line").value_or(0); line > 0; line--) {
    size_t next = text.find('\n', offset);
    if (next == std::string::npos) {
      return text.size();
    }
    offset = next + 1;
  }
  int64_t column = position.getInteger("character").value_or(0);
  while (column > 0 && offset < text.size() && text[offset] != '\n') {
    size_t size = sizeAt(text, offset);
    column -= unitsOf(size);
    offset += size;
  }
  return offset;
}

const json::Object &objectIn(const json::Object &parent, llvm::StringRef name) {
  const json::Object *found = parent.getObject(name);
  if (found == nullptr) {
    throw Refusal("the request has no '" + name.str() + "'");
  }
  return *found;
}

std::string textIn(const json::Object &parent, llvm::StringRef name) {
  std::optional<llvm::StringRef> found = parent.getString(name);
  if (!found) {
    throw Refusal("the request has no '" + name.str() + "'");
  }
  return found->str();
}

class Mailbox {
public:
  void read() {
    while (std::optional<json::Value> message = receive()) {
      std::lock_guard lock(mutex);
      messages.push_back(std::move(*message));
      arrived.notify_one();
    }
    std::lock_guard lock(mutex);
    isClosed = true;
    arrived.notify_one();
  }

  bool isEmpty() {
    std::lock_guard lock(mutex);
    return messages.empty();
  }

  std::optional<json::Value> take() {
    std::unique_lock lock(mutex);
    arrived.wait(lock, [this]() { return !messages.empty() || isClosed; });
    if (messages.empty()) {
      return std::nullopt;
    }
    json::Value message = std::move(messages.front());
    messages.pop_front();
    return message;
  }

private:
  std::mutex mutex;
  std::condition_variable arrived;
  std::deque<json::Value> messages;
  bool isClosed = false;

  static std::optional<json::Value> receive() {
    size_t length = 0;
    std::string line;
    while (std::getline(std::cin, line)) {
      llvm::StringRef header = llvm::StringRef(line).rtrim();
      if (header.consume_front_insensitive("content-length:")) {
        header.trim().getAsInteger(10, length);
      } else if (header.empty() && length > 0) {
        std::string body(length, '\0');
        if (!std::cin.read(body.data(), static_cast<std::streamsize>(length))) {
          return std::nullopt;
        }
        llvm::Expected<json::Value> value = json::parse(body);
        if (value) {
          return std::move(*value);
        }
        llvm::consumeError(value.takeError());
        length = 0;
      }
    }
    return std::nullopt;
  }
};

class Server {
public:
  int run() {
    std::thread([this]() { mailbox.read(); }).detach();
    while (std::optional<json::Value> message = mailbox.take()) {
      const json::Object *request = message->getAsObject();
      if (request == nullptr) {
        continue;
      }
      if (request->getString("method") == "exit") {
        break;
      }
      answer(*request);
      if (isChanged && mailbox.isEmpty()) {
        isChanged = false;
        publish();
      }
    }
    std::cout.flush();
    std::_Exit(!isStopped);
  }

private:
  Mailbox mailbox;
  Overlay documents;
  std::vector<fs::path> folders;
  std::map<fs::path, std::shared_ptr<Analysis>> analyses;
  std::set<fs::path> published;
  bool isChanged = false;
  bool isStopped = false;

  static void send(json::Object message) {
    message["jsonrpc"] = "2.0";
    std::string body;
    llvm::raw_string_ostream(body) << json::Value(std::move(message));
    std::cout << "Content-Length: " << body.size() << "\r\n\r\n" << body << std::flush;
  }

  void answer(const json::Object &request) {
    std::string method = request.getString("method").value_or("").str();
    const json::Value *id = request.get("id");
    const json::Object empty;
    const json::Object *parameters = request.getObject("params");
    if (parameters == nullptr) {
      parameters = &empty;
    }
    try {
      json::Value result = handle(method, *parameters);
      if (id != nullptr) {
        send(json::Object{{"id", *id}, {"result", std::move(result)}});
      }
    } catch (const std::exception &error) {
      if (id != nullptr) {
        send(json::Object{{"id", *id}, {"error", json::Object{{"code", -32803}, {"message", error.what()}}}});
      }
    }
  }

  json::Value handle(const std::string &method, const json::Object &parameters) {
    if (method == "initialize") {
      return initialize(parameters);
    }
    if (method == "shutdown") {
      isStopped = true;
      return nullptr;
    }
    if (method == "textDocument/didOpen") {
      const json::Object &document = objectIn(parameters, "textDocument");
      change(pathOf(textIn(document, "uri")), textIn(document, "text"));
      return nullptr;
    }
    if (method == "textDocument/didChange") {
      const json::Array *changes = parameters.getArray("contentChanges");
      if (changes != nullptr && !changes->empty() && changes->back().getAsObject() != nullptr) {
        change(documentOf(parameters), textIn(*changes->back().getAsObject(), "text"));
      }
      return nullptr;
    }
    if (method == "textDocument/didClose") {
      documents.erase(documentOf(parameters));
      forget();
      return nullptr;
    }
    if (method == "workspace/didChangeWatchedFiles") {
      forget();
      return nullptr;
    }
    if (method == "textDocument/hover") {
      return hover(parameters);
    }
    if (method == "textDocument/definition") {
      return define(parameters);
    }
    if (method == "textDocument/completion") {
      return complete(parameters);
    }
    if (method == "textDocument/references") {
      return findReferences(parameters);
    }
    if (method == "textDocument/prepareRename") {
      return prepareRename(parameters);
    }
    if (method == "textDocument/rename") {
      return rename(parameters);
    }
    if (method == "textDocument/formatting") {
      return format(parameters);
    }
    if (method.starts_with("$/") || method == "initialized") {
      return nullptr;
    }
    throw Refusal("'" + method + "' is not supported");
  }

  json::Value initialize(const json::Object &parameters) {
    if (const json::Array *given = parameters.getArray("workspaceFolders")) {
      for (const json::Value &folder : *given) {
        if (const json::Object *entry = folder.getAsObject()) {
          folders.push_back(pathOf(textIn(*entry, "uri")));
        }
      }
    } else if (std::optional<llvm::StringRef> root = parameters.getString("rootUri")) {
      folders.push_back(pathOf(*root));
    }
    json::Object abilities{
        {"textDocumentSync", 1},
        {"hoverProvider", true},
        {"definitionProvider", true},
        {"referencesProvider", true},
        {"documentFormattingProvider", true},
        {"renameProvider", json::Object{{"prepareProvider", true}}},
        {"completionProvider", json::Object{{"triggerCharacters", json::Array{"."}}}},
    };
    return json::Object{{"capabilities", std::move(abilities)},
                        {"serverInfo", json::Object{{"name", "trust"}, {"version", TRUST_VERSION}}}};
  }

  static fs::path documentOf(const json::Object &parameters) {
    return pathOf(textIn(objectIn(parameters, "textDocument"), "uri"));
  }

  void change(const fs::path &path, std::string text) {
    documents[path] = std::move(text);
    forget();
  }

  void forget() {
    analyses.clear();
    isChanged = true;
  }

  static std::shared_ptr<Analysis> analyze(const fs::path &path, const Overlay &texts) {
    auto analysis = std::make_shared<Analysis>();
    resetTypes();
    std::vector<SourceFile> sources;
    Program program;
    try {
      program = load(path, sources, false, texts);
      program.findsWarnings = true;
      program.findsReferences = true;
      analysis->isParsed = program.errors.empty();
      if (analysis->isParsed) {
        check(program, sources);
      }
    } catch (const CompileError &error) {
      program.errors.push_back(error);
    } catch (const std::exception &error) {
      File &file = analysis->files[path];
      file.problems.insert({0, error.what(), false});
      if (texts.contains(path)) {
        file.text = texts.at(path);
      }
    }
    std::vector<fs::path> paths;
    std::error_code ignored;
    for (const SourceFile &source : sources) {
      fs::path known;
      if (!source.path.starts_with("<")) {
        known = fs::weakly_canonical(source.path, ignored);
        analysis->files[known].text = source.text;
      }
      paths.push_back(known);
    }
    for (const std::vector<CompileError> *list : {&program.errors, &program.warnings}) {
      for (const CompileError &error : *list) {
        if (error.span.file < paths.size() && !paths[error.span.file].empty()) {
          analysis->files[paths[error.span.file]].problems.insert({error.span.offset, error.what(), error.isWarning});
        }
      }
    }
    for (const Reference &reference : program.references) {
      const fs::path &file = paths[reference.span.file];
      if (!file.empty()) {
        Place target = {paths[reference.target.file], reference.target.offset};
        analysis->files[file].mentions.insert({reference.span.offset, {target, reference.name, reference.detail}});
      }
    }
    analysis->completions = std::move(program.completions);
    return analysis;
  }

  std::shared_ptr<Analysis> analysisOf(const fs::path &path) {
    std::shared_ptr<Analysis> &known = analyses[path];
    if (!known) {
      known = analyze(path, documents);
    }
    return known;
  }

  void publish() {
    std::map<fs::path, File> shown;
    for (const auto &[path, text] : documents) {
      if (shown.contains(path)) {
        continue;
      }
      std::shared_ptr<Analysis> analysis = analysisOf(path);
      for (const auto &[file, content] : analysis->files) {
        File &target = shown[file];
        target.text = content.text;
        target.problems.insert(content.problems.begin(), content.problems.end());
      }
    }
    for (const fs::path &path : published) {
      shown.try_emplace(path);
    }
    published.clear();
    for (const auto &[path, file] : shown) {
      json::Array problems;
      for (const Problem &problem : file.problems) {
        size_t length = std::max<size_t>(nameLength(file.text, problem.offset), 1);
        int severity = 1;
        if (problem.isWarning) {
          severity = 2;
        }
        problems.push_back(json::Object{{"range", rangeAt(file.text, problem.offset, length)},
                                        {"severity", severity},
                                        {"source", "trust"},
                                        {"message", problem.message}});
      }
      if (!problems.empty()) {
        published.insert(path);
      }
      json::Object parameters{{"uri", uriOf(path)}, {"diagnostics", std::move(problems)}};
      send(json::Object{{"method", "textDocument/publishDiagnostics"}, {"params", std::move(parameters)}});
    }
  }

  struct Found {
    fs::path path;
    std::string text;
    size_t offset = 0;
    std::vector<Mention> mentions;
  };

  std::optional<Found> mentionAt(const json::Object &parameters) {
    Found found;
    found.path = documentOf(parameters);
    std::shared_ptr<Analysis> analysis = analysisOf(found.path);
    const File &file = analysis->files[found.path];
    size_t offset = offsetAt(file.text, objectIn(parameters, "position"));
    while (offset > 0 && isNamePart(file.text[offset - 1])) {
      offset--;
    }
    found.text = file.text;
    found.offset = offset;
    auto [first, last] = file.mentions.equal_range(offset);
    for (; first != last; ++first) {
      found.mentions.push_back(first->second);
    }
    if (found.mentions.empty()) {
      return std::nullopt;
    }
    return found;
  }

  json::Value hover(const json::Object &parameters) {
    std::optional<Found> found = mentionAt(parameters);
    if (!found) {
      return nullptr;
    }
    std::string shown = "```trust\n" + found->mentions[0].detail + "\n```";
    return json::Object{{"contents", json::Object{{"kind", "markdown"}, {"value", shown}}},
                        {"range", rangeAt(found->text, found->offset, nameLength(found->text, found->offset))}};
  }

  json::Value define(const json::Object &parameters) {
    std::optional<Found> found = mentionAt(parameters);
    json::Array places;
    if (found) {
      std::shared_ptr<Analysis> analysis = analysisOf(found->path);
      for (const Mention &mention : found->mentions) {
        if (!mention.target.path.empty()) {
          const std::string &text = analysis->files[mention.target.path].text;
          places.push_back(locationOf(mention.target.path, text, mention.target.offset));
        }
      }
    }
    return places;
  }

  static json::Object locationOf(const fs::path &path, const std::string &text, size_t offset) {
    return json::Object{{"uri", uriOf(path)}, {"range", rangeAt(text, offset, nameLength(text, offset))}};
  }

  std::vector<Completion> completionsIn(const fs::path &path, std::string text, bool &isParsed) const {
    Overlay texts = documents;
    texts[path] = std::move(text);
    std::shared_ptr<Analysis> analysis = analyze(path, texts);
    isParsed = analysis->isParsed;
    return analysis->completions;
  }

  json::Value complete(const json::Object &parameters) {
    fs::path path = documentOf(parameters);
    const std::string &text = documents.at(path);
    size_t cursor = offsetAt(text, objectIn(parameters, "position"));
    size_t start = cursor;
    while (start > 0 && isNamePart(text[start - 1])) {
      start--;
    }
    size_t end = cursor + nameLength(text, cursor);
    bool isParsed = false;
    std::vector<Completion> found =
        completionsIn(path, text.substr(0, start) + completionName + text.substr(end), isParsed);
    bool isMember = start > 0 && text[start - 1] == '.';
    if (!isParsed) {
      size_t chain = start;
      while (chain > 0 && (isNamePart(text[chain - 1]) || text[chain - 1] == '.' || text[chain - 1] == '?')) {
        chain--;
      }
      size_t line = text.rfind('\n', chain) + 1;
      if (chain == 0) {
        line = 0;
      }
      std::string rest = text.substr(std::min(text.find('\n', cursor), text.size()));
      found = completionsIn(path, text.substr(0, line) + text.substr(chain, start - chain) + completionName + ";" + rest,
                            isParsed);
    }
    json::Array items;
    for (const Completion &completion : found) {
      items.push_back(json::Object{
          {"label", completion.name}, {"detail", completion.detail}, {"kind", kindOf(completion.kind)}});
    }
    if (!isMember) {
      for (const char *word : words) {
        items.push_back(json::Object{{"label", word}, {"kind", 14}});
      }
    }
    return items;
  }

  static int kindOf(CompletionKind kind) {
    switch (kind) {
    case CompletionKind::Function:
      return 3;
    case CompletionKind::Field:
      return 5;
    case CompletionKind::Method:
      return 2;
    case CompletionKind::Type:
      return 7;
    case CompletionKind::Module:
      return 9;
    default:
      return 6;
    }
  }

  std::map<fs::path, File> workspace(const fs::path &opened) {
    std::set<fs::path> paths = {opened};
    for (const auto &[path, text] : documents) {
      paths.insert(path);
    }
    std::error_code ignored;
    for (const fs::path &folder : folders) {
      for (const fs::path &path : findSources({folder.string()})) {
        paths.insert(fs::weakly_canonical(path, ignored));
      }
    }
    std::map<fs::path, File> files;
    for (const fs::path &path : paths) {
      if (files.contains(path)) {
        continue;
      }
      std::shared_ptr<Analysis> analysis = analysisOf(path);
      for (const auto &[name, file] : analysis->files) {
        files.try_emplace(name, file);
      }
    }
    return files;
  }

  json::Value findReferences(const json::Object &parameters) {
    std::optional<Found> found = mentionAt(parameters);
    json::Array places;
    if (!found) {
      return places;
    }
    std::set<Place> targets;
    for (const Mention &mention : found->mentions) {
      targets.insert(mention.target);
    }
    for (const auto &[path, file] : workspace(found->path)) {
      std::set<size_t> offsets;
      for (const auto &[offset, mention] : file.mentions) {
        if (targets.contains(mention.target) && offsets.insert(offset).second) {
          places.push_back(locationOf(path, file.text, offset));
        }
      }
    }
    return places;
  }

  Found renamed(const json::Object &parameters) {
    std::optional<Found> found = mentionAt(parameters);
    if (!found) {
      throw Refusal("there is no name to change here");
    }
    std::string name = found->text.substr(found->offset, nameLength(found->text, found->offset));
    for (const Mention &mention : found->mentions) {
      if (mention.target.path.empty()) {
        throw Refusal("'" + name + "' belongs to the library");
      }
    }
    return *found;
  }

  json::Value prepareRename(const json::Object &parameters) {
    Found found = renamed(parameters);
    return rangeAt(found.text, found.offset, nameLength(found.text, found.offset));
  }

  static std::string describe(const fs::path &path, const Span &span) {
    return path.filename().generic_string() + ":" + std::to_string(span.line) + ":" + std::to_string(span.column);
  }

  static std::string apply(const std::string &text, const std::vector<Edit> &edits) {
    std::string result = text;
    for (auto edit = edits.rbegin(); edit != edits.rend(); ++edit) {
      result.replace(edit->offset, edit->length, edit->text);
    }
    return result;
  }

  static size_t countErrors(const std::map<fs::path, File> &files) {
    size_t count = 0;
    for (const auto &[path, file] : files) {
      count += static_cast<size_t>(
          std::count_if(file.problems.begin(), file.problems.end(), [](const Problem &problem) { return !problem.isWarning; }));
    }
    return count;
  }

  static void requireName(const std::string &name) {
    std::vector<Token> tokens;
    try {
      tokens = tokenize(name, 0);
    } catch (const CompileError &) {
      tokens.clear();
    }
    if (tokens.size() != 2 || tokens[0].kind != TokenKind::Identifier || tokens[0].text != name) {
      throw Refusal("'" + name + "' cannot be used as a name");
    }
  }

  static std::vector<Edit> editsIn(const fs::path &path, const File &file, const Place &target,
                                   const std::string &name, const std::string &wanted, bool isMember) {
    std::vector<Edit> edits;
    std::vector<Token> tokens = tokenize(file.text, 0);
    for (size_t index = 0; index < tokens.size(); index++) {
      const Token &token = tokens[index];
      if (token.text != name || (token.kind != TokenKind::Identifier && token.kind != TokenKind::Keyword)) {
        continue;
      }
      size_t offset = token.span.offset;
      auto [first, last] = file.mentions.equal_range(offset);
      bool follows = index > 0 && (tokens[index - 1].text == "." || tokens[index - 1].text == "?.");
      if (first == last && follows == isMember) {
        throw Refusal("'" + name + "' at " + describe(path, token.span) + " is in code that was not checked");
      }
      bool isTarget = false;
      bool isShared = false;
      for (; first != last; ++first) {
        if (first->second.target == target) {
          isTarget = true;
        } else {
          isShared = true;
        }
      }
      if (!isTarget) {
        continue;
      }
      std::string text = wanted;
      if (isShared && isMember) {
        text = wanted + ": " + name;
      } else if (isShared) {
        text = name + ": " + wanted;
      }
      edits.push_back({offset, token.end - offset, text});
    }
    return edits;
  }

  json::Value rename(const json::Object &parameters) {
    Found found = renamed(parameters);
    std::string wanted = textIn(parameters, "newName");
    requireName(wanted);
    std::string name = found.text.substr(found.offset, nameLength(found.text, found.offset));
    Place target = found.mentions[0].target;
    std::map<fs::path, File> files = workspace(found.path);
    bool isMember = false;
    for (const auto &[path, file] : files) {
      for (const auto &[offset, mention] : file.mentions) {
        if (mention.target == target && offset > 0 && file.text[offset - 1] == '.') {
          isMember = true;
        }
      }
    }
    Overlay changed = documents;
    json::Object changes;
    for (const auto &[path, file] : files) {
      std::vector<Edit> edits = editsIn(path, file, target, name, wanted, isMember);
      if (edits.empty()) {
        continue;
      }
      json::Array list;
      for (const Edit &edit : edits) {
        list.push_back(json::Object{{"range", rangeAt(file.text, edit.offset, edit.length)}, {"newText", edit.text}});
      }
      changes[uriOf(path)] = std::move(list);
      changed[path] = apply(file.text, edits);
    }
    std::map<fs::path, File> after;
    for (const auto &[path, file] : files) {
      if (after.contains(path)) {
        continue;
      }
      std::shared_ptr<Analysis> analysis = analyze(path, changed);
      for (const auto &[other, content] : analysis->files) {
        after.try_emplace(other, content);
      }
    }
    if (countErrors(after) > countErrors(files)) {
      throw Refusal("'" + wanted + "' would break the program, the name may be taken");
    }
    return json::Object{{"changes", std::move(changes)}};
  }

  json::Value format(const json::Object &parameters) {
    const std::string &text = documents.at(documentOf(parameters));
    std::string formatted = formatSource(text, 0);
    json::Array edits;
    if (formatted != text) {
      edits.push_back(json::Object{{"range", rangeAt(text, 0, text.size())}, {"newText", formatted}});
    }
    return edits;
  }
};

}

int serveEditor() {
  return Server().run();
}

}
