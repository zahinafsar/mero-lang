#include "codegen.hpp"
#include "ownership.hpp"

#include <cmath>
#include <functional>
#include <algorithm>
#include <limits>
#include <map>
#include <stdexcept>
#include <unordered_map>

#ifdef __EMSCRIPTEN__
#include "../wasm/backend.hpp"

#include <fstream>
#include <iterator>
#else
#include "debug.hpp"

#include <llvm/Analysis/CGSCCPassManager.h>
#include <llvm/Analysis/LoopAnalysisManager.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/IR/IntrinsicsAArch64.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/MDBuilder.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Host.h>
#include <llvm/TargetParser/Triple.h>
#endif

namespace mero {

namespace {

#ifdef __EMSCRIPTEN__
const char *entryName = "mero_main";
#else
const char *entryName = "main";
#endif

const uint64_t arrayHeaderSize = 32;
const unsigned closureHeaderFields = 4;

struct LoopTargets {
  llvm::BasicBlock *breakBlock;
  llvm::BasicBlock *continueBlock;
  size_t scopeDepth;
  std::vector<std::string> labels = {};
  bool needsLabel = false;
};

struct Slot {
  llvm::Value *address = nullptr;
  bool isBoxed = false;
};

struct Layout {
  llvm::StructType *type = nullptr;
  std::unordered_map<std::string, unsigned> fields;
  bool hasTable = false;
};

struct Callable {
  const FunctionStatement *function = nullptr;
  llvm::Value *code = nullptr;
  llvm::Value *environment = nullptr;
  Signature signature;
  Span span;
};

using Finishers = std::vector<std::function<void()>>;

struct Cleanup {
  const Statement *deferred = nullptr;
  const Variable *variable = nullptr;
  Span span;
  llvm::Value *address = nullptr;
  Type type = Type::Void;
  std::function<void(llvm::Value *)> action = nullptr;
  bool isForErrors = false;
};

struct GeneratorState {
  llvm::Value *object = nullptr;
  Type type = Type::Void;
  llvm::BasicBlock *finalBlock = nullptr;
  llvm::BasicBlock *cleanupBlock = nullptr;
  llvm::BasicBlock *suspendBlock = nullptr;
  bool isAsync = false;
};

struct Handler {
  size_t scopeDepth;
  llvm::BasicBlock *block;
  llvm::Value *address;
};

struct Elements {
  llvm::Value *data;
  llvm::Value *length;
};

struct Place {
  llvm::Value *address = nullptr;
  llvm::Value *object = nullptr;
  std::unique_ptr<Place> base;
  llvm::Value *index = nullptr;
  Type objectType;
  Type type;
  Span span;
  const MemberExpression *member = nullptr;
};

struct Part {
  llvm::Value *value;
  Type type;
  bool isTemporary = false;
  Span span;
};

enum class PartKind {
  String,
  Number,
  Float32,
  Signed,
  Unsigned,
  Boolean,
};

enum ArrayField : unsigned {
  DataField,
  LengthField,
  CapacityField,
};

class Generator {
public:
  Generator(const Program &program, const CodegenOptions &options)
      : program(program), options(options), module("mero", context), builder(context) {
    stringType = llvm::StructType::get(context, {builder.getPtrTy(), builder.getInt64Ty()});
    arrayType = llvm::StructType::get(
        context, {builder.getPtrTy(), builder.getInt64Ty(), builder.getInt64Ty(), builder.getPtrTy()});
    pairType = llvm::StructType::get(context, {builder.getPtrTy(), builder.getPtrTy()});
    unionType = llvm::StructType::get(context, {builder.getInt64Ty(), builder.getInt64Ty(), builder.getInt64Ty()});
    partType = llvm::StructType::get(context, {builder.getInt64Ty(), builder.getInt64Ty(), builder.getInt64Ty()});
    llvm::MDBuilder metadata(context);
    llvm::MDNode *root = metadata.createTBAARoot("mero");
    llvm::MDNode *headerNode = metadata.createTBAAScalarTypeNode("array header", root);
    llvm::MDNode *elementNode = metadata.createTBAAScalarTypeNode("array element", root);
    llvm::MDNode *fieldNode = metadata.createTBAAScalarTypeNode("object field", root);
    fieldTag = metadata.createTBAAStructTagNode(fieldNode, fieldNode, 0);
    headerTag = metadata.createTBAAStructTagNode(headerNode, headerNode, 0);
    elementTag = metadata.createTBAAStructTagNode(elementNode, elementNode, 0);
    lengthRange = metadata.createRange(llvm::APInt(64, 0), llvm::APInt(64, static_cast<uint64_t>(maximumLength) + 1));
  }

  void run() {
#ifndef __EMSCRIPTEN__
    std::unique_ptr<llvm::TargetMachine> machine = createMachine();
    module.setTargetTriple(llvm::Triple(options.target.triple));
    module.setDataLayout(machine->createDataLayout());
#endif
    int32_t line = 1;
    for (const SourceFile &source : options.sources) {
      firstLines.push_back(line);
      line += static_cast<int32_t>(std::count(source.text.begin(), source.text.end(), '\n')) + 1;
    }

    openDebugInfo();
    for (const auto &variable : program.variables) {
      if (variable->isGlobal) {
        llvm::Type *type = lowerType(variable->type);
        globals[variable.get()] =
            new llvm::GlobalVariable(module, type, false, llvm::GlobalValue::InternalLinkage,
                                     llvm::Constant::getNullValue(type), "mero.global." + variable->name);
        describeGlobal(*variable);
      }
    }
    for (const FunctionStatement *function : program.functions) {
      declareFunction(*function);
    }
    for (const FunctionStatement *function : program.functions) {
      if (!function->isAbstract && !function->isForeign) {
        emitFunction(*function);
      }
    }
    emitMain();
    closeDebugInfo();

#ifdef __EMSCRIPTEN__
    std::ifstream input("/lib/mero/runtime.wasm", std::ios::binary);
    std::vector<uint8_t> runtime((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    std::vector<uint8_t> bytes = llvm::writeProgram(module, runtime);
    std::ofstream output(options.objectPath, std::ios::binary);
    output.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
#else
    std::string message;
    llvm::raw_string_ostream stream(message);
    if (llvm::verifyModule(module, &stream)) {
      throw std::runtime_error("internal compiler error: " + stream.str());
    }
    optimize(*machine);
    writeObject(*machine);
#endif
  }

private:
  const Program &program;
  const CodegenOptions &options;
  llvm::LLVMContext context;
  llvm::Module module;
  llvm::IRBuilder<> builder;
  llvm::StructType *stringType = nullptr;
  llvm::StructType *arrayType = nullptr;
  llvm::StructType *partType = nullptr;
  llvm::StructType *pairType = nullptr;
  llvm::StructType *unionType = nullptr;
  std::vector<Type> unionTags = {Type::Undefined, Type::Null};
  llvm::MDNode *fieldTag = nullptr;
  llvm::MDNode *headerTag = nullptr;
  llvm::MDNode *elementTag = nullptr;
  llvm::MDNode *lengthRange = nullptr;
  std::vector<int32_t> firstLines;
  llvm::Function *currentFunction = nullptr;
  std::unordered_map<const Variable *, llvm::Value *> globals;
  std::unordered_map<const Variable *, Slot> slots;
  std::unordered_map<const Shape *, Layout> layouts;
  std::unordered_map<const ClassStatement *, llvm::GlobalVariable *> classTables;
  std::map<std::pair<const Shape *, const Shape *>, llvm::GlobalVariable *> interfaceTables;
  std::map<std::pair<const Shape *, std::string>, llvm::Function *> memberThunks;
  std::unordered_map<const FunctionStatement *, llvm::Function *> valueThunks;
  const FunctionStatement *currentSource = nullptr;
  llvm::Value *currentEnvironment = nullptr;
  std::vector<std::string> pendingLabels;
  std::unordered_map<const FunctionStatement *, llvm::Function *> functions;
  std::vector<LoopTargets> loops;
  std::vector<std::vector<Cleanup>> scopes;
  std::string conversionMessage = "this value changed after it was checked";
  llvm::Value *resultAddress = nullptr;
  std::vector<Handler> handlers;
  bool currentThrows = false;
  Span callSpan;
  std::optional<GeneratorState> generator;
  const Expression *delayedCall = nullptr;
  Span accessSpan;
  llvm::Value *boxedAddress = nullptr;
  Finishers delayedFinishers;
  llvm::Value *currentFrame = nullptr;
#ifdef __EMSCRIPTEN__
  struct PlaceGuard {
    PlaceGuard(Generator &, Span) {}
    ~PlaceGuard() {}
  };

  struct DebugPause {
    explicit DebugPause(Generator &) {}
    ~DebugPause() {}
  };

  void openDebugInfo() {}
  void closeDebugInfo() {}
  void describeGlobal(const Variable &) {}
  void describeFunction(llvm::Function *, const std::string &, Span) {}
  void describeVariable(const Variable &) {}
  void describeParameter(const Variable &, size_t) {}
  void openFrame(const std::string &) {}
  void enterFrame() {}
  void leaveFrame() {}
  void closeFunction() {}
#else
  std::unique_ptr<DebugInfo> debug;

  struct PlaceGuard {
    PlaceGuard(Generator &owner, Span span) : owner(owner), isActive(owner.debug && owner.debug->isOpen()) {
      if (isActive) {
        outer = owner.builder.getCurrentDebugLocation();
        owner.builder.SetCurrentDebugLocation(owner.debug->locate(span));
      }
    }

    ~PlaceGuard() {
      if (isActive) {
        owner.builder.SetCurrentDebugLocation(outer);
      }
    }

    PlaceGuard(const PlaceGuard &) = delete;
    PlaceGuard &operator=(const PlaceGuard &) = delete;

    Generator &owner;
    bool isActive;
    llvm::DebugLoc outer;
  };

  struct DebugPause {
    explicit DebugPause(Generator &owner) : owner(owner) {
      if (owner.debug) {
        outer = owner.debug->pause();
        owner.builder.SetCurrentDebugLocation(llvm::DebugLoc());
      }
    }

    ~DebugPause() {
      if (owner.debug) {
        owner.debug->resume(outer);
      }
    }

    DebugPause(const DebugPause &) = delete;
    DebugPause &operator=(const DebugPause &) = delete;

    Generator &owner;
    DebugPlace outer;
  };

  void openDebugInfo() {
    if (!isDebug() && !options.keepsLines) {
      return;
    }
    debug = std::make_unique<DebugInfo>(
        module, options.sources, [this](Type type) { return lowerType(type); },
        [this](Type type) {
          std::vector<StoredField> fields;
          const Layout &layout = layoutOf(type.shape);
          const llvm::StructLayout *places = module.getDataLayout().getStructLayout(layout.type);
          for (const Member &member : declaredMembers(*type.shape)) {
            auto field = layout.fields.find(member.name);
            if (field != layout.fields.end()) {
              fields.push_back({member.name, member.type, places->getElementOffset(field->second).getFixedValue()});
            }
          }
          return fields;
        },
        [this](Type type) { return tagOf(type); });
  }

  void closeDebugInfo() {
    if (debug) {
      debug->finish();
    }
  }

  void describeGlobal(const Variable &variable) {
    if (debug && !program.isLibrary(variable.span.file)) {
      debug->declareGlobal(llvm::cast<llvm::GlobalVariable>(globals.at(&variable)), variable);
    }
  }

  void describeFunction(llvm::Function *function, const std::string &name, Span span) {
    if (debug) {
      debug->openFunction(function, name, span);
      builder.SetCurrentDebugLocation(debug->locate(span));
    }
  }

  void describeVariable(const Variable &variable) {
    describeParameter(variable, 0);
  }

  void describeParameter(const Variable &variable, size_t position) {
    if (debug && debug->isOpen()) {
      const Slot &slot = slots.at(&variable);
      debug->declareVariable(builder, slot.address, variable, slot.isBoxed, position);
    }
  }

  void openFrame(const std::string &name) {
    if (!isDebug()) {
      return;
    }
    llvm::StructType *type = frameType();
    currentFrame = createTemporary(type, "frame");
    llvm::IRBuilder<> entry(&currentFunction->getEntryBlock(),
                            std::next(llvm::cast<llvm::Instruction>(currentFrame)->getIterator()));
    llvm::Constant *shown = builder.CreateGlobalString(name, "function");
    entry.CreateStore(shown, entry.CreateStructGEP(type, currentFrame, 1));
    entry.CreateStore(builder.getInt64(0), entry.CreateStructGEP(type, currentFrame, 2));
  }

  llvm::StructType *frameType() {
    return llvm::StructType::get(context, {builder.getPtrTy(), builder.getPtrTy(), builder.getInt64Ty(), builder.getPtrTy()});
  }

  void enterFrame() {
    if (currentFrame != nullptr) {
      callRuntime("mero_enter_function", builder.getVoidTy(), {currentFrame});
    }
  }

  void leaveFrame() {
    if (currentFrame != nullptr) {
      llvm::Value *parent = builder.CreateLoad(builder.getPtrTy(), builder.CreateStructGEP(frameType(), currentFrame, 0));
      llvm::Value *newest = builder.CreateLoad(builder.getPtrTy(), builder.CreateStructGEP(frameType(), currentFrame, 3));
      builder.CreateStore(parent, newest);
    }
  }

  static bool runsOwnCode(const llvm::CallInst &call) {
    if (llvm::isa<llvm::IntrinsicInst>(call)) {
      return call.getIntrinsicID() == llvm::Intrinsic::coro_resume;
    }
    const llvm::Function *callee = call.getCalledFunction();
    return callee == nullptr || !callee->getName().starts_with("mero_") || callee->getName() == "mero_run_task";
  }

  void closeFunction() {
    if (currentFrame != nullptr) {
      for (llvm::BasicBlock &block : *currentFunction) {
        for (llvm::Instruction &instruction : block) {
          auto *call = llvm::dyn_cast<llvm::CallInst>(&instruction);
          if (call == nullptr || !call->getDebugLoc() || !runsOwnCode(*call)) {
            continue;
          }
          const llvm::DILocation &place = *call->getDebugLoc();
          size_t file = debug->fileOf(place);
          int64_t line = firstLines[file] + static_cast<int64_t>(place.getLine()) - 1;
          llvm::IRBuilder<> recorder(call);
          recorder.CreateStore(builder.getInt64(static_cast<uint64_t>((line << 32) | place.getColumn())),
                               recorder.CreateStructGEP(frameType(), currentFrame, 2));
        }
      }
    }
    currentFrame = nullptr;
    if (debug) {
      debug->closeFunction();
      builder.SetCurrentDebugLocation(llvm::DebugLoc());
    }
  }
#endif

  static std::string shownName(const FunctionStatement &function) {
    if (function.name.empty()) {
      return "an unnamed function";
    }
    if (function.owner != nullptr) {
      return function.owner->name + "." + function.name;
    }
    return function.name;
  }

  bool isOwnCode(Span span) const {
    return !program.isLibrary(span.file);
  }

  bool probesStack() const {
#ifdef __EMSCRIPTEN__
    return false;
#else
    return options.target.system == System::MacOS || options.target.system == System::Linux;
#endif
  }

  bool returnsIndirectly([[maybe_unused]] llvm::Type *type) const {
#ifdef __EMSCRIPTEN__
    return false;
#else
    return type->isStructTy() && !probesStack();
#endif
  }

  bool isDebug() const {
    return options.mode == BuildMode::Debug;
  }

#ifndef __EMSCRIPTEN__
  std::unique_ptr<llvm::TargetMachine> createMachine() const {
    LLVMInitializeAArch64TargetInfo();
    LLVMInitializeAArch64Target();
    LLVMInitializeAArch64TargetMC();
    LLVMInitializeAArch64AsmPrinter();
    LLVMInitializeX86TargetInfo();
    LLVMInitializeX86Target();
    LLVMInitializeX86TargetMC();
    LLVMInitializeX86AsmPrinter();
    LLVMInitializeWebAssemblyTargetInfo();
    LLVMInitializeWebAssemblyTarget();
    LLVMInitializeWebAssemblyTargetMC();
    LLVMInitializeWebAssemblyAsmPrinter();
    llvm::Triple triple(options.target.triple);
    std::string error;
    const llvm::Target *target = llvm::TargetRegistry::lookupTarget(triple, error);
    if (target == nullptr) {
      throw std::runtime_error(error);
    }
    std::string cpu = options.target.cpu;
    if (options.tuneForHost) {
      cpu = llvm::sys::getHostCPUName().str();
    }
    std::string features;
    if (llvm::Triple(triple).isAArch64()) {
      features = "-enable-select-opt";
    }
    llvm::CodeGenOptLevel level = llvm::CodeGenOptLevel::Aggressive;
    if (isDebug()) {
      level = llvm::CodeGenOptLevel::None;
    }
    std::unique_ptr<llvm::TargetMachine> machine(target->createTargetMachine(
        triple, cpu, features, llvm::TargetOptions(), llvm::Reloc::PIC_, std::nullopt, level));
    if (!machine) {
      throw std::runtime_error("LLVM could not create a target for this machine");
    }
    return machine;
  }

  void optimize(llvm::TargetMachine &machine) {
    llvm::LoopAnalysisManager loopAnalysis;
    llvm::FunctionAnalysisManager functionAnalysis;
    llvm::CGSCCAnalysisManager callGraphAnalysis;
    llvm::ModuleAnalysisManager moduleAnalysis;
    llvm::PassBuilder passes(&machine);
    passes.registerModuleAnalyses(moduleAnalysis);
    passes.registerCGSCCAnalyses(callGraphAnalysis);
    passes.registerFunctionAnalyses(functionAnalysis);
    passes.registerLoopAnalyses(loopAnalysis);
    passes.crossRegisterProxies(loopAnalysis, functionAnalysis, callGraphAnalysis, moduleAnalysis);

    if (isDebug()) {
      passes.buildO0DefaultPipeline(llvm::OptimizationLevel::O0).run(module, moduleAnalysis);
    } else {
      passes.buildPerModuleDefaultPipeline(llvm::OptimizationLevel::O3).run(module, moduleAnalysis);
    }
  }

  void writeObject(llvm::TargetMachine &machine) {
    std::error_code error;
    llvm::raw_fd_ostream output(options.objectPath, error, llvm::sys::fs::OF_None);
    if (error) {
      throw std::runtime_error("cannot write " + options.objectPath + ": " + error.message());
    }
    llvm::legacy::PassManager passes;
    if (machine.addPassesToEmitFile(passes, output, nullptr, llvm::CodeGenFileType::ObjectFile)) {
      throw std::runtime_error("LLVM cannot write object files for this machine");
    }
    passes.run(module);
    output.flush();
  }
#endif

  llvm::Type *lowerType(Type type) {
    switch (type.kind) {
    case TypeKind::Void:
      return builder.getVoidTy();
    case TypeKind::String:
    case TypeKind::Slice:
      return stringType;
    case TypeKind::Array:
    case TypeKind::Allocator:
    case TypeKind::Pointer:
      return builder.getPtrTy();
    case TypeKind::Object:
      if (isStruct(type)) {
        return layoutOf(type.shape).type;
      }
      if (isDynamic(type)) {
        return pairType;
      }
      return builder.getPtrTy();
    case TypeKind::Function:
      return pairType;
    case TypeKind::Enum:
    case TypeKind::Literal:
      return lowerType(underlying(type));
    case TypeKind::Null:
    case TypeKind::Undefined:
    case TypeKind::Never:
      return builder.getInt8Ty();
    case TypeKind::Union:
      if (literalBase(type)) {
        return lowerType(underlying(type));
      }
      if (isNullablePointer(type)) {
        return builder.getPtrTy();
      }
      return unionStorage(type);
    case TypeKind::Tuple: {
      std::vector<llvm::Type *> elements;
      for (Type element : type.alternatives->members) {
        elements.push_back(lowerType(element));
      }
      return llvm::StructType::get(context, elements);
    }
    case TypeKind::FixedArray:
      return llvm::ArrayType::get(lowerType(*type.element), type.length);
    case TypeKind::Number:
      return builder.getDoubleTy();
    case TypeKind::Float32:
      return builder.getFloatTy();
    default:
      return builder.getIntNTy(static_cast<unsigned>(bitWidth(type)));
    }
  }

  llvm::StructType *unionStorage(Type type) {
    uint64_t words = 2;
    for (Type member : storedAlternatives(type)) {
      if (!isNullish(member)) {
        words = std::max(words, (sizeOf(member) + 7) / 8);
      }
    }
    if (words == 2) {
      return unionType;
    }
    return llvm::StructType::get(context, std::vector<llvm::Type *>(words + 1, builder.getInt64Ty()));
  }

  static bool isDynamic(Type type) {
    return type.shape->canonical->isDynamic;
  }

  static bool isMixed(Type type) {
    return (type.kind == TypeKind::Union && !literalBase(type)) || isNullish(type) || type == Type::Never;
  }

  static bool isNullablePointer(Type type) {
    const std::vector<Type> &members = type.alternatives->members;
    if (members.size() != 2 || isNullish(members[0]) == isNullish(members[1])) {
      return false;
    }
    Type member = members[0];
    if (isNullish(member)) {
      member = members[1];
    }
    return member.kind == TypeKind::Array || member.kind == TypeKind::Allocator || member.kind == TypeKind::Pointer ||
           (member.kind == TypeKind::Object && !isDynamic(member));
  }

  static std::vector<Type> storedAlternatives(Type type) {
    std::vector<Type> result;
    for (Type member : alternativesOf(type)) {
      if (member.kind == TypeKind::Literal) {
        member = member.literal->base;
      }
      if (std::find(result.begin(), result.end(), member) == result.end()) {
        result.push_back(member);
      }
    }
    return result;
  }

  uint64_t tagOf(Type member) {
    auto known = std::find(unionTags.begin(), unionTags.end(), member);
    if (known == unionTags.end()) {
      unionTags.push_back(member);
      return unionTags.size() - 1;
    }
    return static_cast<uint64_t>(known - unionTags.begin());
  }

  llvm::Value *emitIsAlternative(llvm::Value *value, Type type, Type member) {
    if (type.kind != TypeKind::Union) {
      return builder.getInt1(widenLiteral(type) == widenLiteral(member));
    }
    std::vector<Type> stored = storedAlternatives(type);
    if (std::find(stored.begin(), stored.end(), member) == stored.end()) {
      return builder.getFalse();
    }
    if (literalBase(type)) {
      return builder.getTrue();
    }
    if (isNullablePointer(type)) {
      if (isNullish(member)) {
        return builder.CreateIsNull(value);
      }
      return builder.CreateIsNotNull(value);
    }
    return builder.CreateICmpEQ(builder.CreateExtractValue(value, 0), builder.getInt64(tagOf(member)));
  }

  llvm::Value *emitInject(llvm::Value *value, Type member, Type type) {
    if (isNullablePointer(type)) {
      if (isNullish(member)) {
        return llvm::ConstantPointerNull::get(builder.getPtrTy());
      }
      return value;
    }
    llvm::StructType *lowered = unionStorage(type);
    std::vector<llvm::Constant *> words(lowered->getNumElements(), builder.getInt64(0));
    words[0] = builder.getInt64(tagOf(member));
    llvm::Constant *empty = llvm::ConstantStruct::get(lowered, words);
    if (isNullish(member)) {
      return empty;
    }
    llvm::Value *storage = createTemporary(lowered, "union");
    builder.CreateStore(empty, storage);
    builder.CreateStore(value, builder.CreateStructGEP(lowered, storage, 1));
    return builder.CreateLoad(lowered, storage);
  }

  llvm::Value *emitExtract(llvm::Value *value, Type type, Type member) {
    if (isNullish(member)) {
      return builder.getInt8(0);
    }
    if (type.kind != TypeKind::Union || literalBase(type) || isNullablePointer(type)) {
      return value;
    }
    llvm::StructType *lowered = unionStorage(type);
    llvm::Value *storage = createTemporary(lowered, "union");
    builder.CreateStore(value, storage);
    return builder.CreateLoad(lowerType(member), builder.CreateStructGEP(lowered, storage, 1));
  }

  void forEachAlternative(llvm::Value *value, Type type, const std::function<void(Type, llvm::Value *)> &emit) {
    llvm::BasicBlock *endBlock = createBlock("endunion");
    for (Type member : storedAlternatives(type)) {
      llvm::BasicBlock *matchBlock = createBlock("alternative");
      llvm::BasicBlock *nextBlock = createBlock("nextalternative");
      builder.CreateCondBr(emitIsAlternative(value, type, member), matchBlock, nextBlock);
      builder.SetInsertPoint(matchBlock);
      emit(member, emitExtract(value, type, member));
      builder.CreateBr(endBlock);
      builder.SetInsertPoint(nextBlock);
    }
    builder.CreateUnreachable();
    builder.SetInsertPoint(endBlock);
  }

  static bool isDowncast(Type source, Type target) {
    return source.kind == TypeKind::Object && target.kind == TypeKind::Object && source != target &&
           source.shape->declaration != nullptr && target.shape->declaration != nullptr &&
           derivesFrom(target.shape->declaration, source.shape->declaration);
  }

  static std::optional<Type> findAlternative(Type member, const std::vector<Type> &wanted) {
    if (std::find(wanted.begin(), wanted.end(), member) != wanted.end()) {
      return member;
    }
    for (Type candidate : wanted) {
      if (isDowncast(candidate, member)) {
        return candidate;
      }
    }
    return std::nullopt;
  }

  static std::vector<Type> findDowncasts(Type member, const std::vector<Type> &wanted) {
    std::vector<Type> result;
    if (findAlternative(member, wanted)) {
      return result;
    }
    for (Type candidate : wanted) {
      if (isDowncast(member, candidate)) {
        result.push_back(candidate);
      }
    }
    return result;
  }

  llvm::Value *convertDowncast(llvm::Value *value, Type source, Type target, Span span) {
    llvm::Value *storage = createTemporary(lowerType(target), "downcast");
    std::vector<Type> wanted = storedAlternatives(target);
    bool isPlain = target.kind != TypeKind::Union;
    auto keep = [&](llvm::Value *inner, Type result) {
      if (!isPlain) {
        inner = emitInject(inner, result, target);
      }
      builder.CreateStore(inner, storage);
    };
    forEachAlternative(value, source, [&](Type member, llvm::Value *inner) {
      if (std::optional<Type> kept = findAlternative(member, wanted)) {
        keep(inner, *kept);
        return;
      }
      std::vector<Type> downcasts = findDowncasts(member, wanted);
      if (!downcasts.empty()) {
        emitLiveCheck(inner, span);
      }
      llvm::BasicBlock *endBlock = createBlock("enddowncast");
      for (Type candidate : downcasts) {
        llvm::BasicBlock *matchBlock = createBlock("downcast");
        llvm::BasicBlock *nextBlock = createBlock("nextdowncast");
        builder.CreateCondBr(emitIsInstance(inner, *candidate.shape->declaration), matchBlock, nextBlock);
        builder.SetInsertPoint(matchBlock);
        keep(inner, candidate);
        builder.CreateBr(endBlock);
        builder.SetInsertPoint(nextBlock);
      }
      emitCheck(builder.getFalse(), conversionMessage, span);
      jumpTo(endBlock);
    });
    return builder.CreateLoad(lowerType(target), storage);
  }

  void collectTables(const ClassStatement &declaration, std::vector<llvm::Value *> &tables) {
    if (!declaration.isAbstract) {
      tables.push_back(classTable(declaration));
    }
    for (const ClassStatement *derived : declaration.derived) {
      collectTables(*derived, tables);
    }
  }

  llvm::Value *emitIsInstance(llvm::Value *object, const ClassStatement &declaration) {
    std::vector<llvm::Value *> tables;
    collectTables(declaration, tables);
    llvm::Value *table = loadClassTable(object);
    llvm::Value *result = builder.getFalse();
    for (llvm::Value *candidate : tables) {
      result = builder.CreateOr(result, builder.CreateICmpEQ(table, candidate));
    }
    return result;
  }

  llvm::Value *emitTest(const TestExpression &test) {
    if (test.kind == ExpressionKind::In) {
      Type type = test.right->type;
      llvm::Value *value = emitExpression(*test.right);
      llvm::Value *result = builder.getFalse();
      for (Type member : storedAlternatives(type)) {
        if (findMember(*member.shape, test.property) != nullptr) {
          result = builder.CreateOr(result, emitIsAlternative(value, type, member));
        }
      }
      return result;
    }
    Type type = test.left->type;
    llvm::Value *value = emitExpression(*test.left);
    llvm::Value *storage = createTemporary(builder.getInt1Ty(), "instance");
    forEachAlternative(value, type, [&](Type member, llvm::Value *object) {
      llvm::Value *result = builder.getFalse();
      if (test.wanted != Type::Void) {
        for (Type option : alternativesOf(test.wanted)) {
          if (option == member || widenLiteral(option) == member) {
            result = builder.getTrue();
          }
        }
      } else if (test.wantsArray) {
        result = builder.getInt1(isSequence(member));
      } else if (member.kind == TypeKind::Object) {
        if (derivesFrom(member.shape->declaration, test.declaration)) {
          result = builder.getTrue();
        } else if (derivesFrom(test.declaration, member.shape->declaration)) {
          emitLiveCheck(object, test.span);
          result = emitIsInstance(object, *test.declaration);
        }
      }
      builder.CreateStore(result, storage);
    });
    return builder.CreateLoad(builder.getInt1Ty(), storage);
  }

  llvm::Value *emitIsMissing(llvm::Value *value, Type type) {
    return builder.CreateOr(emitIsAlternative(value, type, Type::Null), emitIsAlternative(value, type, Type::Undefined));
  }

  llvm::Value *emitNonNull(const NonNullExpression &expression) {
    Type type = expression.operand->type;
    llvm::Value *value = emitExpression(*expression.operand);
    llvm::Value *isMissing = emitIsMissing(value, type);
    if (expression.isGuard) {
      llvm::BasicBlock *presentBlock = createBlock("present");
      builder.CreateCondBr(isMissing, chainExits.back(), presentBlock);
      builder.SetInsertPoint(presentBlock);
    } else {
      emitCheck(builder.CreateNot(isMissing), "this value is null or undefined", expression.span);
    }
    return emitConversion(value, type, expression.type, expression.span);
  }

  llvm::Value *emitChain(const ChainExpression &chain) {
    llvm::BasicBlock *skipBlock = createBlock("skip");
    llvm::BasicBlock *endBlock = createBlock("endchain");
    llvm::Value *storage = nullptr;
    if (chain.type != Type::Void) {
      storage = createTemporary(lowerType(chain.type), "chain");
    }
    chainExits.push_back(skipBlock);
    llvm::Value *value = emitExpression(*chain.operand);
    chainExits.pop_back();
    if (storage != nullptr) {
      builder.CreateStore(emitConversion(value, chain.operand->type, chain.type, chain.span), storage);
    }
    builder.CreateBr(endBlock);
    builder.SetInsertPoint(skipBlock);
    if (storage != nullptr) {
      builder.CreateStore(emitConversion(builder.getInt8(0), Type::Undefined, chain.type, chain.span), storage);
    }
    jumpTo(endBlock);
    if (storage == nullptr) {
      return nullptr;
    }
    return builder.CreateLoad(lowerType(chain.type), storage);
  }

  llvm::Value *emitChoice(llvm::Value *value, Type type, LogicalOperator operation) {
    if (operation == LogicalOperator::Coalesce) {
      return emitIsMissing(value, type);
    }
    llvm::Value *isTrue = emitTruthiness(value, type);
    if (operation == LogicalOperator::And) {
      return isTrue;
    }
    return builder.CreateNot(isTrue);
  }

  llvm::Value *emitMixedLogical(const LogicalExpression &logical) {
    llvm::BasicBlock *keepBlock = createBlock("keep");
    llvm::BasicBlock *rightBlock = createBlock("right");
    llvm::BasicBlock *endBlock = createBlock("endlogical");
    llvm::Value *storage = createTemporary(lowerType(logical.type), "logical");
    llvm::Value *left = emitExpression(*logical.left);
    builder.CreateCondBr(emitChoice(left, logical.left->type, logical.operation), rightBlock, keepBlock);
    builder.SetInsertPoint(keepBlock);
    emitStore(emitConversion(left, logical.left->type, logical.type, logical.span), storage, logical.type);
    builder.CreateBr(endBlock);
    builder.SetInsertPoint(rightBlock);
    emitStore(emitExpression(*logical.right), storage, logical.type);
    jumpTo(endBlock);
    return emitLoad(storage, logical.type);
  }

  llvm::Value *emitLogicalAssign(const AssignExpression &assign) {
    Place place = emitPlace(*assign.target);
    llvm::BasicBlock *writeBlock = createBlock("write");
    llvm::BasicBlock *endBlock = createBlock("endassign");
    llvm::Value *storage = createTemporary(lowerType(place.type), "assigned");
    llvm::Value *current = readPlace(place);
    emitStore(current, storage, place.type);
    builder.CreateCondBr(emitChoice(current, place.type, *assign.logical), writeBlock, endBlock);
    builder.SetInsertPoint(writeBlock);
    llvm::Value *value = emitExpression(*assign.value);
    emitStore(value, storage, place.type);
    writePlace(place, value);
    jumpTo(endBlock);
    return emitLoad(storage, place.type);
  }

  llvm::Value *convertMixed(llvm::Value *value, Type source, Type target, Span span) {
    if (source.kind == TypeKind::Literal) {
      source = source.literal->base;
    }
    bool isPlain = target.kind != TypeKind::Union || literalBase(target).has_value();
    bool isImpossible = source == Type::Never || target == Type::Never || (isNullish(source) && isPlain);
    if (isImpossible) {
      return llvm::Constant::getNullValue(lowerType(target));
    }
    std::vector<Type> wanted = storedAlternatives(target);
    for (Type member : storedAlternatives(source)) {
      if (!findDowncasts(member, wanted).empty()) {
        return convertDowncast(value, source, target, span);
      }
    }
    if (source.kind != TypeKind::Union) {
      return emitInject(value, source, target);
    }
    llvm::Value *isValid = builder.getFalse();
    bool isWhole = true;
    bool isSame = true;
    for (Type member : storedAlternatives(source)) {
      std::optional<Type> kept = findAlternative(member, wanted);
      if (!kept) {
        isWhole = false;
        continue;
      }
      isSame = isSame && *kept == member;
      isValid = builder.CreateOr(isValid, emitIsAlternative(value, source, member));
    }
    if (!isWhole) {
      emitCheck(isValid, conversionMessage, span);
    }
    if (isPlain && isSame) {
      return emitExtract(value, source, wanted[0]);
    }
    bool isStored = source.kind == TypeKind::Union && !isPlain && !isNullablePointer(source) && !isNullablePointer(target);
    if (isSame && isStored && lowerType(source) == lowerType(target)) {
      return value;
    }
    llvm::Value *result = llvm::Constant::getNullValue(lowerType(target));
    for (Type member : storedAlternatives(source)) {
      if (std::optional<Type> kept = findAlternative(member, wanted)) {
        llvm::Value *converted = emitExtract(value, source, member);
        if (!isPlain) {
          converted = emitInject(converted, *kept, target);
        }
        result = builder.CreateSelect(emitIsAlternative(value, source, member), converted, result);
      }
    }
    return result;
  }

  llvm::Value *emitUnionProperty(const MemberExpression &member) {
    llvm::Value *object = emitExpression(*member.object);
    llvm::Value *storage = createTemporary(lowerType(member.type), "property");
    forEachAlternative(object, member.object->type, [&](Type owner, llvm::Value *value) {
      if (owner.kind != TypeKind::Object) {
        llvm::Value *length = nullptr;
        if (owner.kind == TypeKind::Tuple) {
          length = builder.getInt64(owner.alternatives->members.size());
        } else {
          length = emitElements(value, owner, member.span).length;
          if (owner == Type::String && !program.isLibrary(member.span.file)) {
            length = textUnits(value);
          }
        }
        emitStore(emitConversion(emitNatural(length, Type::Number), Type::Number, member.type, member.span), storage,
                  member.type);
        return;
      }
      const Member &found = *findMember(*owner.shape, member.property);
      llvm::Value *address = memberAddress(value, owner, member.property, member.span);
      llvm::Value *loaded = emitLoad(address, found.type, fieldTag);
      emitStore(emitConversion(loaded, found.type, member.type, member.span), storage, member.type);
    });
    return emitLoad(storage, member.type);
  }

  llvm::Value *emitTypeOf(const TypeOfExpression &expression) {
    Type type = expression.operand->type;
    llvm::Value *value = emitExpression(*expression.operand);
    if (!isMixed(type)) {
      return emitString(typeOfName(type));
    }
    llvm::Value *storage = createTemporary(stringType, "typeof");
    forEachAlternative(value, type,
                       [&](Type member, llvm::Value *) { builder.CreateStore(emitString(typeOfName(member)), storage); });
    return builder.CreateLoad(stringType, storage);
  }

  llvm::Value *emitUnionEqual(llvm::Value *left, llvm::Value *right, Type type, Span span) {
    llvm::Value *storage = createTemporary(builder.getInt1Ty(), "same");
    builder.CreateStore(builder.getFalse(), storage);
    forEachAlternative(left, type, [&](Type member, llvm::Value *value) {
      llvm::BasicBlock *sameBlock = createBlock("sametype");
      llvm::BasicBlock *endBlock = createBlock("endsametype");
      builder.CreateCondBr(emitIsAlternative(right, type, member), sameBlock, endBlock);
      builder.SetInsertPoint(sameBlock);
      llvm::Value *isSame = builder.getTrue();
      if (!isNullish(member)) {
        isSame = emitComparison(BinaryOperator::Equal, member, value, emitExtract(right, type, member), span);
      }
      builder.CreateStore(isSame, storage);
      jumpTo(endBlock);
    });
    return builder.CreateLoad(builder.getInt1Ty(), storage);
  }

  static const TypeOfExpression *typeOfOperand(const Expression &expression) {
    if (expression.kind != ExpressionKind::TypeOf) {
      return nullptr;
    }
    return static_cast<const TypeOfExpression *>(&expression);
  }

  llvm::Value *emitMixedEquality(const BinaryExpression &binary) {
    const Expression *value = binary.left.get();
    const Expression *other = binary.right.get();
    if (typeOfOperand(*other) != nullptr || isNullish(value->type)) {
      std::swap(value, other);
    }
    if (const TypeOfExpression *tested = typeOfOperand(*value); tested != nullptr && other->kind == ExpressionKind::String) {
      Type type = tested->operand->type;
      llvm::Value *operand = emitExpression(*tested->operand);
      llvm::Value *result = builder.getFalse();
      for (Type member : storedAlternatives(type)) {
        if (typeOfName(member) == static_cast<const StringExpression &>(*other).value) {
          result = builder.CreateOr(result, emitIsAlternative(operand, type, member));
        }
      }
      return result;
    }
    if (isNullish(other->type)) {
      llvm::Value *operand = emitExpression(*value);
      emitExpression(*other);
      if (!binary.isLoose) {
        return emitIsAlternative(operand, value->type, other->type);
      }
      return builder.CreateOr(emitIsAlternative(operand, value->type, Type::Null),
                              emitIsAlternative(operand, value->type, Type::Undefined));
    }
    if (!isMixed(binary.left->type)) {
      return nullptr;
    }
    llvm::Value *left = emitExpression(*binary.left);
    llvm::Value *right = emitExpression(*binary.right);
    return emitUnionEqual(left, right, binary.left->type, binary.span);
  }

  llvm::Type *valueType(Type type) {
    if (isInline(type)) {
      return builder.getPtrTy();
    }
    return lowerType(type);
  }

  uint64_t sizeOf(Type type) {
    if (type == Type::Void) {
      return 0;
    }
    return module.getDataLayout().getTypeAllocSize(lowerType(type)).getFixedValue();
  }

  llvm::FunctionCallee runtimeFunction(const std::string &name, llvm::Type *result,
                                       const std::vector<llvm::Type *> &parameters) {
    llvm::FunctionCallee callee =
        module.getOrInsertFunction(name, llvm::FunctionType::get(result, parameters, false));
    llvm::cast<llvm::Function>(callee.getCallee())->addFnAttr(llvm::Attribute::NoUnwind);
    return callee;
  }

  llvm::Value *callRuntime(const std::string &name, llvm::Type *result, const std::vector<llvm::Value *> &arguments) {
    std::vector<llvm::Type *> types;
    for (llvm::Value *argument : arguments) {
      types.push_back(argument->getType());
    }
#ifndef __EMSCRIPTEN__
    if (returnsIndirectly(result)) {
      llvm::Value *address = createTemporary(result, "returned");
      std::vector<llvm::Value *> passed = arguments;
      passed.insert(passed.begin(), address);
      types.insert(types.begin(), builder.getPtrTy());
      llvm::FunctionCallee callee = runtimeFunction(name, builder.getVoidTy(), types);
      llvm::Attribute place = llvm::Attribute::getWithStructRetType(context, result);
      llvm::cast<llvm::Function>(callee.getCallee())->addParamAttr(0, place);
      builder.CreateCall(callee, passed)->addParamAttr(0, place);
      return builder.CreateLoad(result, address);
    }
#endif
    return builder.CreateCall(runtimeFunction(name, result, types), arguments);
  }

  llvm::Value *callRuntimeAt(const std::string &name, llvm::Type *result, std::vector<llvm::Value *> arguments,
                             Span span) {
    arguments.push_back(lineOf(span));
    arguments.push_back(builder.getInt32(static_cast<uint32_t>(span.column)));
    return callRuntime(name, result, arguments);
  }

  llvm::AllocaInst *createTemporary(llvm::Type *type, const std::string &name) {
    llvm::BasicBlock &entry = currentFunction->getEntryBlock();
    llvm::IRBuilder<> entryBuilder(&entry, entry.begin());
    return entryBuilder.CreateAlloca(type, nullptr, name);
  }

  bool tracksRaces() const {
    return isDebug() && program.usesThreads;
  }

  void checkRace(llvm::Value *address, bool isWrite) {
    callRuntimeAt("mero_check_race", builder.getVoidTy(), {address, builder.getInt32(isWrite)}, accessSpan);
  }

  bool isShared(const llvm::Value *address, const llvm::MDNode *tag) const {
    if (!tracksRaces() || (currentSource != nullptr && isThreadLibrary(currentSource->span.file))) {
      return false;
    }
    return (tag != nullptr && (tag == fieldTag || tag == elementTag)) || llvm::isa<llvm::GlobalVariable>(address) ||
           address == boxedAddress;
  }

  bool isThreadLibrary(size_t file) const {
    return options.sources[file].path == "<mero:thread>" || options.sources[file].path == "<mero:promise>";
  }

  llvm::Value *emitLoad(llvm::Value *address, Type type, llvm::MDNode *tag = nullptr) {
    if (isShared(address, tag)) {
      checkRace(address, false);
    }
    if (isInline(type)) {
      return address;
    }
    llvm::LoadInst *load = builder.CreateLoad(lowerType(type), address);
    load->setMetadata(llvm::LLVMContext::MD_tbaa, tag);
    bool isObject = type.kind == TypeKind::Object && !isDynamic(type);
    if (type.kind == TypeKind::Array || isObject) {
      uint64_t known = arrayHeaderSize;
      if (isObject) {
        known = std::max<uint64_t>(objectSize(type), 1);
      }
      llvm::Metadata *size = llvm::ConstantAsMetadata::get(builder.getInt64(known));
      llvm::Metadata *alignment = llvm::ConstantAsMetadata::get(builder.getInt64(8));
      llvm::MDNode *nothing = llvm::MDNode::get(context, {});
      load->setMetadata(llvm::LLVMContext::MD_dereferenceable, llvm::MDNode::get(context, size));
      load->setMetadata(llvm::LLVMContext::MD_align, llvm::MDNode::get(context, alignment));
      load->setMetadata(llvm::LLVMContext::MD_nonnull, nothing);
      load->setMetadata(llvm::LLVMContext::MD_noundef, nothing);
    }
    return load;
  }

  void emitStore(llvm::Value *value, llvm::Value *address, Type type, llvm::MDNode *tag = nullptr) {
    if (isShared(address, tag)) {
      checkRace(address, true);
    }
    if (isInline(type)) {
      llvm::MaybeAlign alignment = module.getDataLayout().getABITypeAlign(lowerType(type));
      builder.CreateMemMove(address, alignment, value, alignment, sizeOf(type));
      return;
    }
    builder.CreateStore(value, address)->setMetadata(llvm::LLVMContext::MD_tbaa, tag);
  }

  llvm::Value *emitCopy(llvm::Value *value, Type type) {
    if (type.kind != TypeKind::FixedArray) {
      return value;
    }
    llvm::Value *copy = createTemporary(lowerType(type), "copy");
    emitStore(value, copy, type);
    return copy;
  }

  llvm::AttrBuilder arrayAttributes() {
    llvm::AttrBuilder attributes(context);
    attributes.addDereferenceableAttr(arrayHeaderSize);
    attributes.addAlignmentAttr(llvm::Align(8));
    attributes.addAttribute(llvm::Attribute::NonNull);
    attributes.addAttribute(llvm::Attribute::NoUndef);
    return attributes;
  }

  static bool takesReceiver(const FunctionStatement &function) {
    return function.isInstance() || function.kind == FunctionKind::Closure;
  }

  static std::vector<Type> parameterTypes(const FunctionStatement &function) {
    std::vector<Type> types;
    for (const Parameter &parameter : function.parameters) {
      types.push_back(parameter.type);
    }
    return types;
  }

  llvm::Type *throwingType(llvm::Type *result) {
    if (result->isVoidTy()) {
      return builder.getPtrTy();
    }
    return llvm::StructType::get(context, {result, builder.getPtrTy()});
  }

  void emitSuccess(llvm::Value *value) {
    leaveFrame();
    bool isEmpty = value == nullptr || value->getType()->isVoidTy();
    llvm::Value *nothing = llvm::ConstantPointerNull::get(builder.getPtrTy());
    if (!currentThrows) {
      if (isEmpty) {
        builder.CreateRetVoid();
      } else {
        builder.CreateRet(value);
      }
    } else if (isEmpty) {
      builder.CreateRet(nothing);
    } else {
      llvm::Value *pair = builder.CreateInsertValue(llvm::PoisonValue::get(currentFunction->getReturnType()), value, 0);
      builder.CreateRet(builder.CreateInsertValue(pair, nothing, 1));
    }
  }

  void emitThrowExit(llvm::Value *error) {
    if (!handlers.empty()) {
      Handler handler = handlers.back();
      emitCleanups(handler.scopeDepth, error);
      builder.CreateStore(error, handler.address);
      builder.CreateBr(handler.block);
      return;
    }
    emitCleanups(0, error);
    if (generator) {
      builder.CreateStore(error, generatorField("failure"));
      builder.CreateBr(generator->finalBlock);
      return;
    }
    if (!currentThrows) {
      emitUncaught(error);
      return;
    }
    leaveFrame();
    llvm::Type *type = currentFunction->getReturnType();
    if (type->isPointerTy()) {
      builder.CreateRet(error);
      return;
    }
    builder.CreateRet(builder.CreateInsertValue(llvm::PoisonValue::get(type), error, 1));
  }

  llvm::Value *generatorField(const std::string &name) {
    return fieldAddress(generator->object, generator->type, name);
  }

  void emitSuspend(bool isFinal, bool isFirst = false) {
    if (!generator->isAsync && !isFirst) {
      leaveFrame();
    }
    llvm::Value *signal = builder.CreateIntrinsic(
        llvm::Intrinsic::coro_suspend, {}, {llvm::ConstantTokenNone::get(context), builder.getInt1(isFinal)});
    llvm::BasicBlock *resumeBlock = createBlock("resumed");
    llvm::SwitchInst *choice = builder.CreateSwitch(signal, generator->suspendBlock, 2);
    choice->addCase(builder.getInt8(0), resumeBlock);
    choice->addCase(builder.getInt8(1), generator->cleanupBlock);
    builder.SetInsertPoint(resumeBlock);
    if (generator->isAsync) {
      return;
    }
    if (isFinal) {
      builder.CreateUnreachable();
      return;
    }
    enterFrame();
    llvm::BasicBlock *closeBlock = createBlock("close");
    llvm::BasicBlock *continueBlock = createBlock("continue");
    llvm::Value *isClosing = emitLoad(generatorField("isClosing"), Type::Boolean, fieldTag);
    builder.CreateCondBr(isClosing, closeBlock, continueBlock, llvm::MDBuilder(context).createUnlikelyBranchWeights());
    builder.SetInsertPoint(closeBlock);
    emitCleanups(0, nullptr, true);
    builder.CreateBr(generator->finalBlock);
    builder.SetInsertPoint(continueBlock);
  }

  void emitGenerator(const FunctionStatement &function, llvm::Function *lowered) {
    lowered->setPresplitCoroutine();
    llvm::Value *nothing = llvm::ConstantPointerNull::get(builder.getPtrTy());
    llvm::Value *identity = builder.CreateIntrinsic(llvm::Intrinsic::coro_id, {},
                                                    {builder.getInt32(16), nothing, nothing, nothing});
    llvm::Value *size = builder.CreateIntrinsic(llvm::Intrinsic::coro_size, {builder.getInt64Ty()}, {});
    llvm::Value *memory = callRuntimeAt("mero_create_generator", builder.getPtrTy(), {size}, function.span);
    llvm::Value *frame = builder.CreateIntrinsic(llvm::Intrinsic::coro_begin, {}, {identity, memory});

    Type type = function.generatorType;
    llvm::Value *object = callRuntimeAt("mero_create_generator", builder.getPtrTy(),
                                        {builder.getInt64(objectSize(type))}, function.span);
    builder.CreateMemSet(object, builder.getInt8(0), objectSize(type), llvm::Align(8));
    emitConstruct(*type.shape->declaration, object, {}, 0);
    generator = GeneratorState{object, type, createBlock("final"), createBlock("cleanup"), createBlock("suspend")};
    emitStore(builder.CreatePtrToInt(frame, builder.getInt64Ty()), generatorField("frame"), Type::Unumber64, fieldTag);
    llvm::Value *result = emitConversion(object, type, *function.returnType, function.span);

    emitParameters(function, lowered);
    emitSuspend(false, true);
    declareHoisted(function.hoisted, function.span);
    emitStatement(*function.body);
    emitCleanups(0);
    builder.CreateBr(generator->finalBlock);

    builder.SetInsertPoint(generator->finalBlock);
    emitStore(builder.getTrue(), generatorField("isDone"), Type::Boolean, fieldTag);
    emitSuspend(true);

    builder.SetInsertPoint(generator->cleanupBlock);
    llvm::Value *released = builder.CreateIntrinsic(llvm::Intrinsic::coro_free, {}, {identity, frame});
    callRuntimeAt("mero_free_object", builder.getVoidTy(), {released}, function.span);
    builder.CreateBr(generator->suspendBlock);

    builder.SetInsertPoint(generator->suspendBlock);
    builder.CreateIntrinsic(llvm::Intrinsic::coro_end, {},
                            {frame, builder.getFalse(), llvm::ConstantTokenNone::get(context)});
    builder.CreateRet(result);
  }

  bool isPromise(Type type) const {
    return type.kind == TypeKind::Object && program.promise != nullptr && type.shape->origin == program.promise;
  }

  bool isGeneral(Type type) const {
    if (isPromise(type)) {
      return true;
    }
    const ClassStatement *declaration = type.shape->declaration;
    return declaration != nullptr && program.isLibrary(declaration->span.file) && declaration->name.starts_with("Thread<");
  }

  llvm::Value *taskOf(llvm::Value *promise, Type type) {
    return fieldAddress(promise, type, "task");
  }

  llvm::Value *allocatePromise(Type type, Span span) {
    llvm::Value *object =
        callRuntimeAt("mero_create_promise", builder.getPtrTy(), {builder.getInt64(objectSize(type))}, span);
    builder.CreateMemSet(object, builder.getInt8(0), objectSize(type), llvm::Align(8));
    return object;
  }

  void keepCaptures(const FunctionStatement &function) {
    for (const Variable *variable : function.captures) {
      Slot &slot = slots.at(variable);
      if (variable->isBoxed) {
        llvm::Value *box = builder.CreateLoad(builder.getPtrTy(), slot.address);
        llvm::Value *kept = createTemporary(builder.getPtrTy(), "kept");
        builder.CreateStore(box, kept);
        callRuntime("mero_retain_box", builder.getVoidTy(), {box});
        slot.address = kept;
        Cleanup cleanup;
        cleanup.span = function.span;
        cleanup.address = kept;
        scopes.back().push_back(cleanup);
      } else {
        llvm::Value *kept = createTemporary(lowerType(variable->type), "kept");
        emitStore(emitLoad(slot.address, variable->type), kept, variable->type);
        slot.address = kept;
      }
    }
  }

  void emitAsync(const FunctionStatement &function, llvm::Function *lowered) {
    lowered->setPresplitCoroutine();
    llvm::Value *nothing = llvm::ConstantPointerNull::get(builder.getPtrTy());
    llvm::Value *identity = builder.CreateIntrinsic(llvm::Intrinsic::coro_id, {},
                                                    {builder.getInt32(16), nothing, nothing, nothing});
    llvm::Value *size = builder.CreateIntrinsic(llvm::Intrinsic::coro_size, {builder.getInt64Ty()}, {});
    llvm::Value *memory = callRuntimeAt("mero_create_frame", builder.getPtrTy(), {size}, function.span);
    llvm::Value *frame = builder.CreateIntrinsic(llvm::Intrinsic::coro_begin, {}, {identity, memory});

    Type type = function.generatorType;
    llvm::Value *object = allocatePromise(type, function.span);
    generator = GeneratorState{object, type, createBlock("final"), createBlock("cleanup"), createBlock("suspend"), true};
    callRuntime("mero_begin_task", builder.getVoidTy(), {taskOf(object, type), frame});
    enterFrame();
    keepCaptures(function);
    emitParameters(function, lowered);
    declareHoisted(function.hoisted, function.span);
    emitStatement(*function.body);
    emitCleanups(0);
    builder.CreateBr(generator->finalBlock);

    builder.SetInsertPoint(generator->finalBlock);
    llvm::Value *failure = builder.CreateLoad(builder.getPtrTy(), generatorField("failure"));
    llvm::Value *isForgotten =
        callRuntime("mero_finish_task", builder.getInt32Ty(), {taskOf(object, type), failure});
    llvm::BasicBlock *forgetBlock = createBlock("forget");
    builder.CreateCondBr(builder.CreateICmpNE(isForgotten, builder.getInt32(0)), forgetBlock, generator->cleanupBlock);
    builder.SetInsertPoint(forgetBlock);
    callRuntimeAt("mero_free_promise", builder.getVoidTy(), {object}, function.span);
    builder.CreateBr(generator->cleanupBlock);

    builder.SetInsertPoint(generator->cleanupBlock);
    llvm::Value *released = builder.CreateIntrinsic(llvm::Intrinsic::coro_free, {}, {identity, frame});
    callRuntime("mero_free_frame", builder.getVoidTy(), {released});
    builder.CreateBr(generator->suspendBlock);

    builder.SetInsertPoint(generator->suspendBlock);
    builder.CreateIntrinsic(llvm::Intrinsic::coro_end, {},
                            {frame, builder.getFalse(), llvm::ConstantTokenNone::get(context)});
    builder.CreateRet(object);
  }

  llvm::Value *placePromise(llvm::Value *promise, const Expression &call) {
    if (isDebug() && promise != nullptr && isPromise(call.type)) {
      callRuntimeAt("mero_place_promise", builder.getVoidTy(), {promise}, call.span);
    }
    return promise;
  }

  llvm::Value *emitAwait(const AwaitExpression &await) {
    const Expression &operand = *await.operand;
    Type type = operand.type;
    Span span = await.span;
    const Expression *outerDelay = std::exchange(delayedCall, &operand);
    Finishers outerFinishers = std::exchange(delayedFinishers, {});
    llvm::Value *promise = emitExpression(operand);
    delayedCall = outerDelay;
    Finishers finishers = std::exchange(delayedFinishers, std::move(outerFinishers));
    if (isDebug()) {
      callRuntimeAt("mero_check_promise", builder.getVoidTy(), {promise}, span);
    }
    llvm::Value *task = taskOf(promise, type);
    if (generator) {
      llvm::Value *isLibrary = builder.getInt32(program.isLibrary(span.file));
      llvm::Value *isReady = callRuntimeAt("mero_await_task", builder.getInt32Ty(), {task, isLibrary}, span);
      llvm::BasicBlock *waitBlock = createBlock("wait");
      llvm::BasicBlock *readyBlock = createBlock("ready");
      builder.CreateCondBr(builder.CreateICmpNE(isReady, builder.getInt32(0)), readyBlock, waitBlock);
      builder.SetInsertPoint(waitBlock);
      emitSuspend(false);
      builder.CreateBr(readyBlock);
      builder.SetInsertPoint(readyBlock);
    } else {
      callRuntimeAt("mero_run_task", builder.getVoidTy(), {task}, span);
    }
    Type result = type.shape->arguments[0];
    Type stored = unionOf({result, Type::Undefined});
    llvm::Value *error = builder.CreateLoad(builder.getPtrTy(), fieldAddress(promise, type, "failure"));
    llvm::Value *value = nullptr;
    if (result != Type::Undefined && result != Type::Never) {
      value = emitLoad(fieldAddress(promise, type, "result"), stored, fieldTag);
    }
    emitFree(promise, type, span);
    finish(finishers);
    if (program.valuesThrow) {
      splitResult(error, true);
    }
    if (result == Type::Never) {
      return nullptr;
    }
    if (value == nullptr) {
      return builder.getInt8(0);
    }
    if (stored != result) {
      return emitConversion(value, stored, result, span);
    }
    return value;
  }

  llvm::Value *emitYield(const YieldExpression &yield) {
    if (yield.isDelegate) {
      const auto &loop = static_cast<const ForOfStatement &>(*yield.loop);
      llvm::Value *address = declareLocal(*loop.result, yield.span);
      builder.CreateStore(llvm::Constant::getNullValue(lowerType(loop.result->type)), address);
      emitForOf(loop);
      return emitLoad(address, loop.result->type);
    }
    llvm::Value *value = emitExpression(*yield.operand);
    emitStore(value, generatorField("current"), yield.operand->type, fieldTag);
    emitSuspend(false);
    if (!yield.isUsed || yield.type == Type::Undefined) {
      return builder.getInt8(0);
    }
    Type stored = unionOf({yield.type, Type::Undefined});
    llvm::Value *sent = emitLoad(generatorField("sent"), stored, fieldTag);
    if (stored == yield.type) {
      return sent;
    }
    emitCheck(builder.CreateNot(emitIsAlternative(sent, stored, Type::Undefined)),
              "this yield needs a value, so call next with one", yield.span);
    return emitConversion(sent, stored, yield.type, yield.span);
  }

  llvm::Value *emitGeneratorCall(const CallExpression &call, llvm::Value *object, Type type) {
    llvm::Value *address = emitLoad(fieldAddress(object, type, "frame"), Type::Unumber64, fieldTag);
    llvm::Value *frame = builder.CreateIntToPtr(address, builder.getPtrTy());
    if (call.builtin == Builtin::DestroyGenerator) {
      return builder.CreateIntrinsic(llvm::Intrinsic::coro_destroy, {}, {frame});
    }
    llvm::Value *running = fieldAddress(object, type, "isRunning");
    emitCheck(builder.CreateNot(emitLoad(running, Type::Boolean, fieldTag)), "this generator is already running",
              call.span);
    emitStore(builder.getTrue(), running, Type::Boolean, fieldTag);
    builder.CreateIntrinsic(llvm::Intrinsic::coro_resume, {}, {frame});
    emitStore(builder.getFalse(), running, Type::Boolean, fieldTag);
    if (call.builtin == Builtin::ResumeGenerator && program.valuesThrow) {
      llvm::Value *failure = fieldAddress(object, type, "failure");
      llvm::Value *error = builder.CreateLoad(builder.getPtrTy(), failure);
      builder.CreateStore(llvm::ConstantPointerNull::get(builder.getPtrTy()), failure);
      splitResult(error, true);
    }
    return nullptr;
  }

  void emitUncaught(llvm::Value *error) {
    Type type = objectOf(program.errorClass->shape);
    std::vector<llvm::Value *> arguments;
    for (const char *name : {"name", "message"}) {
      llvm::Value *text = emitLoad(fieldAddress(error, type, name), Type::String, fieldTag);
      arguments.push_back(builder.CreateExtractValue(text, 0));
      arguments.push_back(textBytes(text));
    }
    for (const char *name : {"%line", "%column"}) {
      arguments.push_back(emitLoad(fieldAddress(error, type, name), Type::Number32, fieldTag));
    }
    callRuntime("mero_uncaught", builder.getVoidTy(), arguments);
    builder.CreateUnreachable();
  }

  llvm::Value *splitResult(llvm::Value *result, bool throws) {
    if (!throws) {
      return result;
    }
    llvm::Value *error = result;
    llvm::Value *value = nullptr;
    if (!result->getType()->isPointerTy()) {
      value = builder.CreateExtractValue(result, 0);
      error = builder.CreateExtractValue(result, 1);
    }
    llvm::BasicBlock *failBlock = createBlock("fail");
    llvm::BasicBlock *resumeBlock = createBlock("resume");
    builder.CreateCondBr(builder.CreateIsNull(error), resumeBlock, failBlock,
                         llvm::MDBuilder(context).createLikelyBranchWeights());
    builder.SetInsertPoint(failBlock);
    emitThrowExit(error);
    builder.SetInsertPoint(resumeBlock);
    return value;
  }

  size_t hold(std::function<void()> release) {
    Cleanup cleanup;
    cleanup.isForErrors = true;
    cleanup.action = [release](llvm::Value *) { release(); };
    scopes.back().push_back(cleanup);
    return scopes.back().size() - 1;
  }

  size_t holdValue(llvm::Value *value, Type type, Span span) {
    return hold([this, value, type, span]() { emitFree(value, type, span); });
  }

  void dropHolds(size_t mark) {
    scopes.back().resize(mark);
  }

  bool isError(Type type) const {
    return type.kind == TypeKind::Object && type.shape->declaration != nullptr &&
           derivesFrom(type.shape->declaration, program.errorClass);
  }

  void emitTry(const TryStatement &statement) {
    scopes.emplace_back();
    if (statement.finalizer) {
      Cleanup cleanup;
      cleanup.deferred = statement.finalizer.get();
      cleanup.span = statement.span;
      scopes.back().push_back(cleanup);
    }
    if (!statement.handler) {
      emitStatement(*statement.body);
    } else {
      llvm::Value *caught = createTemporary(builder.getPtrTy(), "caught");
      llvm::BasicBlock *catchBlock = createBlock("catch");
      llvm::BasicBlock *endBlock = createBlock("endtry");
      handlers.push_back({scopes.size(), catchBlock, caught});
      emitStatement(*statement.body);
      handlers.pop_back();
      builder.CreateBr(endBlock);
      builder.SetInsertPoint(catchBlock);
      scopes.emplace_back();
      Type type = statement.variable->type;
      llvm::Value *error = builder.CreateLoad(builder.getPtrTy(), caught);
      emitStore(error, declareLocal(*statement.variable, statement.nameSpan), type);
      Cleanup cleanup;
      cleanup.action = [this, error, type, span = statement.nameSpan](llvm::Value *thrown) {
        releaseCaught(error, thrown, type, span);
      };
      scopes.back().push_back(cleanup);
      emitStatement(*statement.handler);
      emitCleanups(scopes.size() - 1);
      scopes.pop_back();
      jumpTo(endBlock);
    }
    emitCleanups(scopes.size() - 1);
    scopes.pop_back();
  }

  void releaseCaught(llvm::Value *caught, llvm::Value *thrown, Type type, Span span) {
    if (thrown == nullptr) {
      emitFree(caught, type, span);
      return;
    }
    llvm::BasicBlock *releaseBlock = createBlock("release");
    llvm::BasicBlock *endBlock = createBlock("endrelease");
    builder.CreateCondBr(builder.CreateICmpEQ(caught, thrown), endBlock, releaseBlock);
    builder.SetInsertPoint(releaseBlock);
    emitFree(caught, type, span);
    jumpTo(endBlock);
  }

  llvm::FunctionType *lowerSignature(const std::vector<Type> &parameters, Type result, bool hasReceiver,
                                     bool hasCount, bool throws = false) {
    std::vector<llvm::Type *> types;
    llvm::Type *lowered = lowerType(result);
    if (result.kind == TypeKind::FixedArray) {
      types.push_back(builder.getPtrTy());
      lowered = builder.getVoidTy();
    }
    if (hasReceiver) {
      types.push_back(builder.getPtrTy());
    }
    for (Type parameter : parameters) {
      types.push_back(valueType(parameter));
    }
    if (hasCount) {
      types.push_back(builder.getInt32Ty());
    }
    if (throws) {
      lowered = throwingType(lowered);
    }
    return llvm::FunctionType::get(lowered, types, false);
  }

  llvm::Function *createFunction(llvm::FunctionType *type, const std::string &name) {
    auto *function = llvm::Function::Create(type, llvm::GlobalValue::InternalLinkage, name, module);
    function->addFnAttr(llvm::Attribute::NoUnwind);
    if (probesStack()) {
      function->addFnAttr("probe-stack", "inline-asm");
    }
    return function;
  }

  static std::string symbolName(const FunctionStatement &function) {
    std::string name = "mero.";
    if (function.owner != nullptr) {
      name += function.owner->name + ".";
    }
    if (function.name.empty()) {
      return name + "function";
    }
    return name + function.name;
  }

  void declareFunction(const FunctionStatement &function) {
    if (function.isForeign) {
      return;
    }
    llvm::FunctionType *type = lowerSignature(parameterTypes(function), *function.returnType,
                                              takesReceiver(function), function.takesCount, function.throws);
    if (function.isAbstract || function.isForeign) {
      return;
    }
    llvm::Function *lowered = createFunction(type, symbolName(function));
    unsigned offset = static_cast<unsigned>(firstParameter(function));
    for (size_t index = 0; index < function.parameters.size(); index++) {
      if (function.parameters[index].type.kind == TypeKind::Array) {
        lowered->addParamAttrs(static_cast<unsigned>(index) + offset, arrayAttributes());
      }
    }
    if (function.isInstance()) {
      llvm::AttrBuilder attributes(context);
      attributes.addDereferenceableAttr(std::max<uint64_t>(objectSize(objectOf(function.owner->shape)), 1));
      attributes.addAlignmentAttr(llvm::Align(8));
      attributes.addAttribute(llvm::Attribute::NonNull);
      attributes.addAttribute(llvm::Attribute::NoUndef);
      lowered->addParamAttrs(offset - 1, attributes);
    }
    if (function.returnType->kind == TypeKind::Array && !function.throws) {
      lowered->addRetAttrs(arrayAttributes());
    }
    functions[&function] = lowered;
  }

  static size_t firstParameter(const FunctionStatement &function) {
    size_t offset = 0;
    if (function.returnType->kind == TypeKind::FixedArray) {
      offset++;
    }
    if (takesReceiver(function)) {
      offset++;
    }
    return offset;
  }

  llvm::BasicBlock *createBlock(const std::string &name) {
    return llvm::BasicBlock::Create(context, name, currentFunction);
  }

  llvm::StructType *boxType(Type type) {
    return llvm::StructType::get(context, {builder.getInt64Ty(), lowerType(type)});
  }

  llvm::Value *createBox(Type type, Span span) {
    uint64_t size = module.getDataLayout().getTypeAllocSize(boxType(type)).getFixedValue();
    return callRuntimeAt("mero_create_box", builder.getPtrTy(), {builder.getInt64(size)}, span);
  }

  llvm::Value *boxValue(llvm::Value *box, Type type) {
    return builder.CreateStructGEP(boxType(type), box, 1);
  }

  llvm::Value *declareLocal(const Variable &variable, Span span) {
    llvm::Value *address = createLocal(variable, span);
    describeVariable(variable);
    return address;
  }

  llvm::Value *createLocal(const Variable &variable, Span span) {
    if (!variable.isBoxed) {
      llvm::Value *address = createTemporary(lowerType(variable.type), variable.name);
      slots[&variable] = {address, false};
      return address;
    }
    llvm::Value *address = createTemporary(builder.getPtrTy(), variable.name + ".box");
    slots[&variable] = {address, true};
    llvm::Value *box = createBox(variable.type, span);
    builder.CreateStore(box, address);
    Cleanup cleanup;
    cleanup.span = span;
    cleanup.address = address;
    scopes.back().push_back(cleanup);
    return boxValue(box, variable.type);
  }

  llvm::Value *addressOf(const Variable *variable) {
    auto global = globals.find(variable);
    if (global != globals.end()) {
      return global->second;
    }
    const Slot &slot = slots.at(variable);
    if (!slot.isBoxed) {
      return slot.address;
    }
    boxedAddress = boxValue(builder.CreateLoad(builder.getPtrTy(), slot.address), variable->type);
    return boxedAddress;
  }

  void declareHoisted(const std::vector<Variable *> &variables, Span span) {
    for (const Variable *variable : variables) {
      if (variable->type != Type::Void) {
        llvm::Value *address = declareLocal(*variable, span);
        builder.CreateStore(llvm::Constant::getNullValue(lowerType(variable->type)), address);
      }
    }
  }

  void startFunction(llvm::Function *function) {
    currentFunction = function;
    loops.clear();
    scopes.clear();
    slots.clear();
    handlers.clear();
    currentThrows = false;
    generator.reset();
    pendingLabels.clear();
    resultAddress = nullptr;
    currentEnvironment = nullptr;
    currentSource = nullptr;
    currentFrame = nullptr;
    builder.SetInsertPoint(createBlock("entry"));
  }

  static std::string nativeName(const std::string &name) {
    std::string result = "mero_";
    for (char character : name) {
      if (std::isupper(static_cast<unsigned char>(character))) {
        result += '_';
      }
      result += static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
    }
    return result;
  }

#ifndef __EMSCRIPTEN__
  llvm::Value *emitAtomic(const std::string &name, const std::vector<llvm::Value *> &arguments) {
    llvm::Value *address = builder.CreateIntToPtr(arguments[0], builder.getPtrTy());
    llvm::AtomicOrdering order = llvm::AtomicOrdering::SequentiallyConsistent;
    llvm::Align alignment(8);
    if (name == "atomicLoad") {
      llvm::LoadInst *load = builder.CreateAlignedLoad(builder.getInt64Ty(), address, alignment);
      load->setAtomic(order);
      return load;
    }
    if (name == "atomicStore") {
      llvm::StoreInst *store = builder.CreateAlignedStore(arguments[1], address, alignment);
      store->setAtomic(order);
      return store;
    }
    if (name == "atomicAdd") {
      return builder.CreateAtomicRMW(llvm::AtomicRMWInst::Add, address, arguments[1], alignment, order);
    }
    if (name == "atomicExchange") {
      return builder.CreateAtomicRMW(llvm::AtomicRMWInst::Xchg, address, arguments[1], alignment, order);
    }
    llvm::Value *result = builder.CreateAtomicCmpXchg(address, arguments[1], arguments[2], alignment, order, order);
    return builder.CreateExtractValue(result, 1);
  }
#endif

  llvm::Value *emitIntrinsic([[maybe_unused]] const std::string &name,
                             [[maybe_unused]] const std::vector<llvm::Value *> &arguments) {
#ifndef __EMSCRIPTEN__
    static const std::map<std::string, llvm::Intrinsic::ID> intrinsics = {
        {"floor", llvm::Intrinsic::floor}, {"ceil", llvm::Intrinsic::ceil},   {"trunc", llvm::Intrinsic::trunc},
        {"sqrt", llvm::Intrinsic::sqrt},   {"abs", llvm::Intrinsic::fabs},    {"minimum", llvm::Intrinsic::minimum},
        {"maximum", llvm::Intrinsic::maximum},
    };
    auto entry = intrinsics.find(name);
    if (entry != intrinsics.end()) {
      return builder.CreateIntrinsic(entry->second, {arguments[0]->getType()}, arguments);
    }
#ifndef __EMSCRIPTEN__
    if (!isDebug() && name.starts_with("atomic")) {
      return emitAtomic(name, arguments);
    }
#endif
#endif
    return nullptr;
  }

  void emitNative(const FunctionStatement &function, llvm::Function *lowered) {
    lowered->addFnAttr(llvm::Attribute::AlwaysInline);
    bool isPacked = options.sources[function.span.file].path == "<mero:text>";
    std::vector<llvm::Value *> arguments;
    for (unsigned index = 0; index < function.parameters.size(); index++) {
      llvm::Value *value = lowered->getArg(index);
      Type type = function.parameters[index].type;
      if (type == Type::String) {
        arguments.push_back(builder.CreateExtractValue(value, 0));
        if (isPacked) {
          arguments.push_back(builder.CreateExtractValue(value, 1));
        } else {
          arguments.push_back(textBytes(value));
        }
      } else if (type.kind == TypeKind::Slice) {
        arguments.push_back(builder.CreateExtractValue(value, 0));
        arguments.push_back(builder.CreateExtractValue(value, 1));
      } else if (type.kind == TypeKind::Function) {
        arguments.push_back(builder.CreateExtractValue(value, 0));
        arguments.push_back(builder.CreateExtractValue(value, 1));
      } else if (type == Type::Boolean) {
        arguments.push_back(builder.CreateZExt(value, builder.getInt32Ty()));
      } else {
        arguments.push_back(value);
      }
    }
    if (function.name == "isPlainText") {
      builder.CreateRet(hasPlainText(lowered->getArg(0)));
      return;
    }
    if (function.name == "jsonSchema") {
      builder.CreateRet(emitString(program.jsonSchema));
      return;
    }
    if (llvm::Value *value = emitIntrinsic(function.name, arguments)) {
      if (*function.returnType == Type::Void) {
        builder.CreateRetVoid();
      } else {
        builder.CreateRet(value);
      }
      return;
    }
    Type type = *function.returnType;
    llvm::Type *result = lowerType(type);
    if (type == Type::Boolean) {
      result = builder.getInt32Ty();
    } else if (type == Type::Never) {
      result = builder.getVoidTy();
    }
    llvm::Value *value = callRuntime(nativeName(function.name), result, arguments);
    if (type == Type::Never) {
      builder.CreateUnreachable();
    } else if (type == Type::Void) {
      builder.CreateRetVoid();
    } else if (type == Type::Boolean) {
      builder.CreateRet(builder.CreateICmpNE(value, builder.getInt32(0)));
    } else if (type == Type::String && !isPacked && function.name != "inputLine") {
      builder.CreateRet(packText(value));
    } else {
      builder.CreateRet(value);
    }
  }

  llvm::Value *enterLibrary(const FunctionStatement &function, Span span) {
    size_t file = function.span.file;
    bool isBuiltIn = file == program.prelude && !tracksRaces();
    bool isEntry = program.isLibrary(file) && !isBuiltIn && !function.isNative && !program.isLibrary(span.file);
    if (!isEntry) {
      return nullptr;
    }
    return callRuntimeAt("mero_enter_library", builder.getInt64Ty(), {}, span);
  }

  void leaveLibrary(llvm::Value *previous) {
    if (previous != nullptr) {
      callRuntime("mero_leave_library", builder.getVoidTy(), {previous});
    }
  }

  static bool isWrittenRecord(const Expression &expression) {
    if (expression.kind != ExpressionKind::Call) {
      return false;
    }
    const auto &call = static_cast<const CallExpression &>(expression);
    if (call.function == nullptr || call.function->owner != nullptr) {
      return false;
    }
    if (call.function->name.starts_with("createRecord<")) {
      return true;
    }
    return (call.function->name.starts_with("withEntry<") || call.function->name.starts_with("withEntries<")) &&
           isWrittenRecord(withoutCasts(*call.arguments[0]));
  }

  static bool isWritten(const Expression &expression) {
    const Expression &plain = withoutCasts(expression);
    if (isWrittenRecord(plain)) {
      return true;
    }
    if (plain.kind == ExpressionKind::Object || ownsTemporary(plain) || ownsArray(plain)) {
      return true;
    }
    if (plain.kind != ExpressionKind::Array || plain.type.kind != TypeKind::Tuple) {
      return false;
    }
    const std::vector<ExpressionPointer> &elements = static_cast<const ArrayExpression &>(plain).elements;
    return std::any_of(elements.begin(), elements.end(),
                       [](const ExpressionPointer &element) { return isWritten(*element); });
  }

  void freeList(llvm::Value *array, const Expression &expression, bool isDeep) {
    if (isDeep) {
      std::string name = "mero_free_lists";
      if (*expression.type.element == Type::String) {
        name = "mero_free_texts";
      }
      callRuntimeAt(name, builder.getVoidTy(), {array}, expression.span);
    }
    emitFree(array, expression.type, expression.span);
  }

  llvm::Value *keepText(llvm::Value *view, Span span) {
    llvm::Value *copy =
        callRuntimeAt("mero_text_at", stringType, {builder.CreateExtractValue(view, 0), textBytes(view)}, span);
    return createPair(builder.CreateExtractValue(copy, 0), builder.CreateExtractValue(view, 1));
  }

  void freePart(llvm::Value *value, Type type, const Expression &expression) {
    const Expression &plain = withoutCasts(expression);
    if (type == plain.type || (type.kind == TypeKind::Array && plain.type.kind == TypeKind::Array)) {
      freeWritten(value, plain);
    } else if (type.kind == TypeKind::Union && findAlternative(plain.type, storedAlternatives(type))) {
      freeWritten(convertMixed(value, type, plain.type, plain.span), plain);
    }
  }

  void freeWritten(llvm::Value *value, const Expression &expression) {
    if (expression.kind == ExpressionKind::Object) {
      for (const ObjectEntry &entry : static_cast<const ObjectExpression &>(expression).entries) {
        const Member *member = findMember(*expression.type.shape, entry.name);
        if (!entry.isSpread && member != nullptr && isWritten(*entry.value)) {
          freePart(emitLoad(fieldAddress(value, expression.type, entry.name), member->type, fieldTag), member->type,
                   *entry.value);
        }
      }
    }
    if (expression.kind == ExpressionKind::Array) {
      const std::vector<ExpressionPointer> &elements = static_cast<const ArrayExpression &>(expression).elements;
      bool hasSpread = std::any_of(elements.begin(), elements.end(), [](const ExpressionPointer &element) {
        return element->kind == ExpressionKind::Spread;
      });
      for (size_t index = 0; index < elements.size() && !hasSpread; index++) {
        if (!isWritten(*elements[index])) {
          continue;
        }
        if (expression.type.kind == TypeKind::Tuple) {
          Type type = expression.type.alternatives->members[index];
          freePart(builder.CreateExtractValue(value, static_cast<unsigned>(index)), type, *elements[index]);
        } else if (expression.type.kind == TypeKind::Array) {
          Type type = *expression.type.element;
          llvm::Value *address =
              builder.CreateConstInBoundsGEP1_64(lowerType(type), loadHeader(value, DataField), index);
          freePart(emitLoad(address, type, elementTag), type, *elements[index]);
        }
      }
    }
    if (expression.type.kind != TypeKind::Tuple) {
      emitFree(value, expression.type, expression.span);
    }
  }

  void freeBorrowedArguments(const FunctionStatement &function, const std::vector<ExpressionPointer> &expressions,
                             const std::vector<llvm::Value *> &values, Finishers &finishers) {
    size_t file = function.span.file;
    bool isGiven = function.name == "send" && function.owner != nullptr && function.owner->name.starts_with("Channel<");
    if (!program.isLibrary(file) || file == program.prelude || function.returnsView || isGiven) {
      return;
    }
    for (size_t index = 0; index < expressions.size(); index++) {
      const Expression &argument = *expressions[index];
      const Expression *plain = &argument;
      while (plain->kind == ExpressionKind::Cast) {
        plain = static_cast<const CastExpression &>(*plain).operand.get();
      }
      bool isHandled = plain->kind == ExpressionKind::Array && static_cast<const ArrayExpression &>(*plain).isTemporary;
      if (index == 0 && (function.returnsFirst || function.keepsFirst)) {
        continue;
      }
      bool isOwned = ownsTemporary(*plain) || (ownsArray(*plain) && argument.type.kind == TypeKind::Array);
      if (argument.type.kind == TypeKind::Slice && ownsArray(*plain) && viewedArrays.contains(plain)) {
        bool isDeep = index == 0 && function.consumesElements && ownsElements(*plain);
        addFinisher(finishers, [this, array = viewedArrays.at(plain), plain, isDeep]() {
          freeList(array, *plain, isDeep);
        });
        continue;
      }
      if (index >= function.keepsFrom) {
        continue;
      }
      if (function.keepsElements && ownsArray(*plain) && argument.type.kind == TypeKind::Array) {
        addFinisher(finishers, [this, value = values[index], &argument]() {
          emitFree(value, argument.type, argument.span);
        });
        continue;
      }
      bool isReleased = index < function.parameters.size() && function.parameters[index].isBorrowed;
      bool isLiteral = plain->kind == ExpressionKind::Array || isWrittenRecord(*plain);
      if (isLiteral && argument.type.kind == TypeKind::Union && !isHandled && !isReleased) {
        addFinisher(finishers, [this, value = values[index], &argument]() { freePart(value, argument.type, argument); });
        continue;
      }
      if (isWrittenRecord(*plain) && !isReleased) {
        addFinisher(finishers, [this, value = values[index], plain]() { freeWritten(value, *plain); });
        continue;
      }
      bool isOptional = program.isLibrary(function.span.file) && argument.type.kind == TypeKind::Union;
      bool isCreated = plain->kind == ExpressionKind::New &&
                       !static_cast<const NewExpression &>(*plain).isCached && plain->type.kind == TypeKind::Object &&
                       argument.type == plain->type && options.sources[file].path == "<mero:object>";
      if (isCreated) {
        addFinisher(finishers, [this, value = values[index], plain]() { emitFree(value, plain->type, plain->span); });
        continue;
      }
      if (plain->kind == ExpressionKind::Object && (argument.type == plain->type || isOptional) && !isReleased) {
        addFinisher(finishers, [this, value = values[index], plain]() { freeWritten(value, *plain); });
      } else if (isOwned && !isHandled && !isReleased) {
        addFinisher(finishers, [this, value = values[index], &argument, plain]() {
          if (plain->kind == ExpressionKind::Array) {
            freeWritten(value, *plain);
          } else {
            emitFree(value, argument.type, argument.span);
          }
        });
      }
    }
  }

  void emitFunction(const FunctionStatement &function) {
    llvm::Function *lowered = functions.at(&function);
    startFunction(lowered);
    if (function.isNative) {
      emitNative(function, lowered);
      return;
    }
    currentSource = &function;
    currentThrows = function.throws;
    scopes.emplace_back();
    if (isOwnCode(function.span)) {
      describeFunction(lowered, shownName(function), function.span);
      openFrame(shownName(function));
    }
    emitFunctionBody(function, lowered);
    closeFunction();
  }

  void emitFunctionBody(const FunctionStatement &function, llvm::Function *lowered) {
    unsigned offset = static_cast<unsigned>(firstParameter(function));
    if (function.returnType->kind == TypeKind::FixedArray) {
      resultAddress = lowered->getArg(0);
    }
    if (function.isInstance()) {
      builder.CreateStore(lowered->getArg(offset - 1), declareLocal(*function.thisVariable, function.span));
    }
    if (function.kind == FunctionKind::Closure) {
      currentEnvironment = lowered->getArg(offset - 1);
      openEnvironment(function);
    }
    if (function.isGenerator) {
      emitGenerator(function, lowered);
      return;
    }
    if (function.isAsync) {
      emitAsync(function, lowered);
      return;
    }
    enterFrame();
    emitParameters(function, lowered);
    declareHoisted(function.hoisted, function.span);
    if (function.kind == FunctionKind::Initializer) {
      emitFieldInitializers(function);
    }
    if (function.kind == FunctionKind::Constructor) {
      emitConstructorBody(function);
    } else {
      emitStatement(*function.body);
    }
    if (*function.returnType == Type::Void) {
      emitCleanups(0);
      emitSuccess(nullptr);
    } else {
      builder.CreateUnreachable();
    }
  }

  void emitParameters(const FunctionStatement &function, llvm::Function *lowered) {
    unsigned offset = static_cast<unsigned>(firstParameter(function));
    for (size_t index = 0; index < function.parameters.size(); index++) {
      const Parameter &parameter = function.parameters[index];
      if (parameter.variable != nullptr) {
        emitParameter(parameter, index, lowered->getArg(static_cast<unsigned>(index) + offset), lowered);
      }
    }
  }

  void emitParameter(const Parameter &parameter, size_t index, llvm::Value *argument, llvm::Function *lowered) {
    const Variable &variable = *parameter.variable;
    bool isDirect = !variable.isBoxed && !parameter.defaultValue && !generator;
    if (variable.type.kind == TypeKind::FixedArray && isDirect) {
      slots[&variable] = {argument, false};
      describeParameter(variable, index + 1);
      return;
    }
    llvm::Value *address = createLocal(variable, parameter.span);
    describeParameter(variable, index + 1);
    if (!parameter.defaultValue) {
      emitStore(argument, address, variable.type);
      return;
    }
    llvm::BasicBlock *givenBlock = createBlock("given");
    llvm::BasicBlock *missingBlock = createBlock("missing");
    llvm::BasicBlock *endBlock = createBlock("enddefault");
    llvm::Value *count = lowered->getArg(static_cast<unsigned>(lowered->arg_size()) - 1);
    builder.CreateCondBr(builder.CreateICmpUGT(count, builder.getInt32(static_cast<uint32_t>(index))), givenBlock,
                         missingBlock);
    builder.SetInsertPoint(givenBlock);
    emitStore(argument, address, variable.type);
    builder.CreateBr(endBlock);
    builder.SetInsertPoint(missingBlock);
    emitStore(emitExpression(*parameter.defaultValue), address, variable.type);
    jumpTo(endBlock);
  }

  void emitFieldInitializers(const FunctionStatement &function) {
    Type type = objectOf(function.owner->shape);
    llvm::Value *object = emitLoad(addressOf(function.thisVariable), type);
    for (const ClassField &field : function.owner->fields) {
      if (!field.isStatic && field.initializer) {
        llvm::Value *value = emitExpression(*field.initializer);
        emitStore(value, fieldAddress(object, type, field.name), field.type, fieldTag);
      }
    }
  }

  void emitConstructorBody(const FunctionStatement &function) {
    const ClassStatement &owner = *function.owner;
    Type type = objectOf(owner.shape);
    const std::vector<StatementPointer> &statements = function.body->statements;
    scopes.emplace_back();
    size_t start = 0;
    if (owner.base != nullptr) {
      emitStatement(*statements[0]);
      start = 1;
    }
    llvm::Value *object = emitLoad(addressOf(function.thisVariable), type);
    for (const Parameter &parameter : function.parameters) {
      if (parameter.isProperty) {
        llvm::Value *value = emitLoad(addressOf(parameter.variable), parameter.type);
        emitStore(value, fieldAddress(object, type, parameter.name), parameter.type, fieldTag);
      }
    }
    splitResult(builder.CreateCall(functions.at(owner.initializer.get()), {object}), owner.initializer->throws);
    for (size_t index = start; index < statements.size(); index++) {
      emitStatement(*statements[index]);
    }
    emitCleanups(scopes.size() - 1);
    scopes.pop_back();
  }

  llvm::Constant *createTable(const std::vector<llvm::Constant *> &values, llvm::Type *type, const std::string &name) {
    llvm::ArrayType *table = llvm::ArrayType::get(type, values.size());
    return new llvm::GlobalVariable(module, table, true, llvm::GlobalValue::InternalLinkage,
                                    llvm::ConstantArray::get(table, values), name);
  }

  llvm::Constant *lineOf(Span span) {
    return builder.getInt32(static_cast<uint32_t>(firstLines[span.file] + span.line - 1));
  }

  void emitMain() {
    std::vector<llvm::Type *> parameters;
#ifndef __EMSCRIPTEN__
    if (!program.isLibraryBuild) {
      parameters = {builder.getInt32Ty(), builder.getPtrTy()};
    }
#endif
    auto *type = llvm::FunctionType::get(builder.getInt32Ty(), parameters, false);
    llvm::GlobalValue::LinkageTypes linkage = llvm::GlobalValue::ExternalLinkage;
    std::string name = entryName;
    uint32_t startFlags = isDebug();
    if (program.isLibraryBuild) {
      linkage = llvm::GlobalValue::InternalLinkage;
      name = "mero.initialize";
      startFlags |= 2;
    }
#ifndef __EMSCRIPTEN__
    if (options.target.system == System::Web && !program.isLibraryBuild) {
      name = "__main_argc_argv";
    }
#endif
    auto *main = llvm::Function::Create(type, linkage, name, module);
    main->addFnAttr(llvm::Attribute::NoUnwind);
    if (probesStack()) {
      main->addFnAttr("probe-stack", "inline-asm");
    }
    startFunction(main);
    if (!program.isLibraryBuild) {
      describeFunction(main, "main", Span());
      openFrame("");
    }
    if (!parameters.empty()) {
      callRuntime("mero_keep_arguments", builder.getVoidTy(), {main->getArg(0), main->getArg(1)});
    }
    std::vector<llvm::Constant *> paths;
    std::vector<llvm::Constant *> lines;
    for (size_t index = 0; index < options.sources.size(); index++) {
      paths.push_back(builder.CreateGlobalString(options.sources[index].path, "source"));
      lines.push_back(builder.getInt32(static_cast<uint32_t>(firstLines[index])));
    }
    callRuntime("mero_start", builder.getVoidTy(),
                {builder.getInt32(startFlags), createTable(paths, builder.getPtrTy(), "mero.paths"),
                 createTable(lines, builder.getInt32Ty(), "mero.lines"),
                 builder.getInt32(static_cast<uint32_t>(paths.size()))});
    if (program.promise != nullptr) {
      callRuntime("mero_start_tasks", builder.getVoidTy(), {createResumer(), createReporter()});
    }
    enterFrame();
    scopes.emplace_back();
    for (size_t file : program.order) {
      if (!program.modules[file]->isEvaluated) {
        continue;
      }
      for (const StatementPointer &statement : program.modules[file]->statements) {
        if (statement->kind != StatementKind::Function) {
          emitStatement(*statement);
        }
      }
    }
    if (program.promise != nullptr) {
      callRuntime("mero_finish_loop", builder.getInt32Ty(), {});
    }
    if (program.isLibraryBuild) {
      scopes.pop_back();
      builder.CreateRet(builder.getInt32(0));
#ifndef __EMSCRIPTEN__
      emitForeignExports(main);
#endif
      return;
    }
    emitCleanups(0);
    scopes.pop_back();
    callRuntime("mero_finish", builder.getVoidTy(), {});
    builder.CreateRet(builder.getInt32(0));
    closeFunction();
  }

  void jumpTo(llvm::BasicBlock *block) {
    builder.CreateBr(block);
    builder.SetInsertPoint(block);
  }

  void startUnreachableBlock() {
    builder.SetInsertPoint(createBlock("unreachable"));
  }

  void emitStatement(const Statement &statement) {
    PlaceGuard place(*this, statement.span);
    switch (statement.kind) {
    case StatementKind::Empty:
    case StatementKind::Function:
    case StatementKind::Enum:
    case StatementKind::TypeDeclaration:
      return;
    case StatementKind::Class:
      for (const ClassField &field : static_cast<const ClassStatement &>(statement).fields) {
        if (field.isStatic && field.initializer) {
          emitStore(emitExpression(*field.initializer), addressOf(field.variable), field.type);
        }
      }
      return;
    case StatementKind::Switch:
      emitSwitch(static_cast<const SwitchStatement &>(statement));
      return;
    case StatementKind::Label:
      emitLabel(static_cast<const LabelStatement &>(statement));
      return;
    case StatementKind::Expression: {
      const Expression &expression = *static_cast<const ExpressionStatement &>(statement).expression;
      llvm::Value *value = emitExpression(expression);
      if (expression.kind == ExpressionKind::Call && (ownsTemporary(expression) || ownsArray(expression))) {
        emitFree(value, expression.type, expression.span);
      }
      return;
    }
    case StatementKind::Variable:
      emitVariables(static_cast<const VariableStatement &>(statement));
      return;
    case StatementKind::Block:
      scopes.emplace_back();
      for (const StatementPointer &child : static_cast<const BlockStatement &>(statement).statements) {
        emitStatement(*child);
      }
      emitCleanups(scopes.size() - 1);
      scopes.pop_back();
      return;
    case StatementKind::Defer:
      {
        Cleanup cleanup;
        cleanup.deferred = static_cast<const DeferStatement &>(statement).body.get();
        cleanup.isForErrors = static_cast<const DeferStatement &>(statement).isForErrors;
        cleanup.span = statement.span;
        scopes.back().push_back(cleanup);
      }
      return;
    case StatementKind::Throw:
      emitThrowExit(emitExpression(*static_cast<const ThrowStatement &>(statement).value));
      startUnreachableBlock();
      return;
    case StatementKind::Try:
      emitTry(static_cast<const TryStatement &>(statement));
      return;
    case StatementKind::ForOf:
      emitForOf(static_cast<const ForOfStatement &>(statement));
      return;
    case StatementKind::If:
      emitIf(static_cast<const IfStatement &>(statement));
      return;
    case StatementKind::While:
    case StatementKind::DoWhile:
      emitWhile(static_cast<const WhileStatement &>(statement));
      return;
    case StatementKind::For:
      emitFor(static_cast<const ForStatement &>(statement));
      return;
    case StatementKind::Return:
      emitReturn(static_cast<const ReturnStatement &>(statement));
      return;
    case StatementKind::Break:
    case StatementKind::Continue: {
      const LoopTargets &target = findTarget(static_cast<const JumpStatement &>(statement));
      llvm::BasicBlock *block = target.continueBlock;
      if (statement.kind == StatementKind::Break) {
        block = target.breakBlock;
      }
      emitCleanups(target.scopeDepth);
      builder.CreateBr(block);
      startUnreachableBlock();
      return;
    }
    }
  }

  const LoopTargets &findTarget(const JumpStatement &statement) const {
    for (size_t index = loops.size(); index > 0; index--) {
      const LoopTargets &target = loops[index - 1];
      bool matches = !target.needsLabel &&
                     (statement.kind == StatementKind::Break || target.continueBlock != nullptr);
      if (!statement.label.empty()) {
        matches = std::find(target.labels.begin(), target.labels.end(), statement.label) != target.labels.end();
      }
      if (matches) {
        return target;
      }
    }
    throw std::runtime_error("internal compiler error: unexpected jump");
  }

  void emitLabel(const LabelStatement &statement) {
    pendingLabels.push_back(statement.name);
    StatementKind kind = statement.body->kind;
    if (kind == StatementKind::Label || kind == StatementKind::While || kind == StatementKind::DoWhile ||
        kind == StatementKind::For || kind == StatementKind::ForOf || kind == StatementKind::Switch) {
      emitStatement(*statement.body);
      return;
    }
    llvm::BasicBlock *endBlock = createBlock("endlabel");
    loops.push_back({endBlock, nullptr, scopes.size(), std::exchange(pendingLabels, {}), true});
    emitStatement(*statement.body);
    loops.pop_back();
    jumpTo(endBlock);
  }

  void emitSwitch(const SwitchStatement &statement) {
    std::vector<std::string> labels = std::exchange(pendingLabels, {});
    llvm::Value *value = emitExpression(*statement.value);
    Type type = underlying(statement.value->type);
    llvm::BasicBlock *endBlock = createBlock("endswitch");
    llvm::BasicBlock *defaultBlock = endBlock;
    std::vector<llvm::BasicBlock *> blocks;
    for (const SwitchClause &clause : statement.clauses) {
      blocks.push_back(createBlock("clause"));
      if (!clause.test) {
        defaultBlock = blocks.back();
        continue;
      }
      llvm::Value *test = emitExpression(*clause.test);
      llvm::BasicBlock *nextBlock = createBlock("nextcase");
      builder.CreateCondBr(emitComparison(BinaryOperator::Equal, type, value, test, clause.span), blocks.back(),
                           nextBlock);
      builder.SetInsertPoint(nextBlock);
    }
    builder.CreateBr(defaultBlock);
    loops.push_back({endBlock, nullptr, scopes.size(), labels, false});
    for (size_t index = 0; index < blocks.size(); index++) {
      builder.SetInsertPoint(blocks[index]);
      emitStatement(*statement.clauses[index].body);
      if (index + 1 < blocks.size()) {
        builder.CreateBr(blocks[index + 1]);
      } else {
        builder.CreateBr(endBlock);
      }
    }
    loops.pop_back();
    builder.SetInsertPoint(endBlock);
  }

  void emitCleanups(size_t depth, llvm::Value *error = nullptr, bool isClosing = false) {
    for (size_t scope = scopes.size(); scope > depth; scope--) {
      for (size_t index = scopes[scope - 1].size(); index > 0; index--) {
        Cleanup cleanup = scopes[scope - 1][index - 1];
        if (cleanup.isForErrors && error == nullptr && !(isClosing && cleanup.action)) {
          continue;
        }
        if (cleanup.action) {
          cleanup.action(error);
        } else if (cleanup.deferred != nullptr) {
          std::vector<LoopTargets> outerLoops = std::exchange(loops, {});
          emitStatement(*cleanup.deferred);
          loops = std::move(outerLoops);
        } else if (cleanup.variable != nullptr) {
          Type type = cleanup.variable->type;
          emitFree(emitLoad(addressOf(cleanup.variable), type), type, cleanup.span);
        } else if (cleanup.type != Type::Void) {
          emitFree(emitLoad(cleanup.address, cleanup.type), cleanup.type, cleanup.span);
        } else {
          llvm::Value *box = builder.CreateLoad(builder.getPtrTy(), cleanup.address);
          callRuntimeAt("mero_release_box", builder.getVoidTy(), {box}, cleanup.span);
        }
      }
    }
  }

  llvm::Value *addressOfObject(llvm::Value *value, Type type) {
    if (isDynamic(type)) {
      return builder.CreateExtractValue(value, 0);
    }
    return value;
  }

  static bool isFresh(const Expression &expression) {
    if (expression.kind == ExpressionKind::New) {
      return true;
    }
    return expression.kind == ExpressionKind::Call && static_cast<const CallExpression &>(expression).isFresh;
  }

  void emitIteration(const ForOfStatement &statement) {
    Span span = statement.iterable->span;
    std::vector<std::string> labels = std::exchange(pendingLabels, {});
    Type type = statement.source->type;
    Type iteratorType = statement.iterator->type;
    scopes.emplace_back();
    llvm::Value *source = emitExpression(*statement.iterable);
    emitStore(source, declareLocal(*statement.source, span), type);
    if (isFresh(*statement.iterable)) {
      Cleanup cleanup;
      cleanup.span = span;
      cleanup.variable = statement.source;
      scopes.back().push_back(cleanup);
    }
    llvm::Value *iterator = emitExpression(*statement.start);
    llvm::Value *iteratorAddress = declareLocal(*statement.iterator, span);
    emitStore(iterator, iteratorAddress, iteratorType);
    Cleanup cleanup;
    cleanup.span = span;
    cleanup.action = [this, source, iterator, type, iteratorType, span](llvm::Value *) {
      llvm::BasicBlock *freeBlock = createBlock("freeiterator");
      llvm::BasicBlock *endBlock = createBlock("endfree");
      builder.CreateCondBr(builder.CreateICmpEQ(addressOfObject(source, type), addressOfObject(iterator, iteratorType)),
                           endBlock, freeBlock);
      builder.SetInsertPoint(freeBlock);
      emitFree(iterator, iteratorType, span);
      jumpTo(endBlock);
    };
    scopes.back().push_back(cleanup);

    llvm::BasicBlock *conditionBlock = createBlock("condition");
    llvm::BasicBlock *bodyBlock = createBlock("body");
    llvm::BasicBlock *endBlock = createBlock("endloop");
    jumpTo(conditionBlock);
    llvm::Value *step = emitExpression(*statement.step);
    Type stepType = statement.step->type;
    llvm::BasicBlock *doneBlock = createBlock("done");
    builder.CreateCondBr(builder.CreateExtractValue(step, 0), doneBlock, bodyBlock);
    builder.SetInsertPoint(doneBlock);
    if (statement.result != nullptr) {
      Type result = statement.result->type;
      emitStore(emitConversion(builder.CreateExtractValue(step, 1), stepType.alternatives->members[1], result, span),
                addressOf(statement.result), result);
    }
    builder.CreateBr(endBlock);
    builder.SetInsertPoint(bodyBlock);
    scopes.emplace_back();
    Type element = statement.variable->type;
    llvm::Value *value = emitConversion(builder.CreateExtractValue(step, 1), stepType.alternatives->members[1], element, span);
    emitStore(value, declareLocal(*statement.variable, statement.nameSpan), element);
    loops.push_back({endBlock, conditionBlock, scopes.size() - 1, labels});
    emitStatement(*statement.body);
    loops.pop_back();
    emitCleanups(scopes.size() - 1);
    scopes.pop_back();
    builder.CreateBr(conditionBlock);
    builder.SetInsertPoint(endBlock);
    emitCleanups(scopes.size() - 1);
    scopes.pop_back();
  }

  llvm::Value *emitMix(llvm::Value *bits) {
    llvm::Value *mixed = builder.CreateMul(bits, builder.getInt64(0x9E3779B97F4A7C15ull));
    return builder.CreateXor(mixed, builder.CreateLShr(mixed, 32));
  }

  llvm::Value *emitHash(llvm::Value *value, Type type) {
    type = underlying(type);
    if (isMixed(type)) {
      llvm::Value *storage = createTemporary(builder.getInt64Ty(), "hash");
      forEachAlternative(value, type, [&](Type member, llvm::Value *inner) {
        llvm::Value *hash = builder.getInt64(0);
        if (!isNullish(member)) {
          hash = emitHash(inner, member);
        }
        builder.CreateStore(emitMix(builder.CreateAdd(hash, builder.getInt64(tagOf(member) + 1))), storage);
      });
      return builder.CreateLoad(builder.getInt64Ty(), storage);
    }
    if (type == Type::String) {
      return callRuntime("mero_hash_text", builder.getInt64Ty(),
                         {builder.CreateExtractValue(value, 0), textBytes(value)});
    }
    if (type == Type::Number || type == Type::Float32) {
      value = builder.CreateFPExt(value, builder.getDoubleTy());
      llvm::Value *isNumber = builder.CreateFCmpORD(value, value);
      value = builder.CreateSelect(isNumber, builder.CreateFAdd(value, llvm::ConstantFP::get(builder.getDoubleTy(), 0.0)),
                                   llvm::ConstantFP::getNaN(builder.getDoubleTy()));
      return emitMix(builder.CreateBitCast(value, builder.getInt64Ty()));
    }
    if (type == Type::Boolean || isInteger(type)) {
      return emitMix(builder.CreateIntCast(value, builder.getInt64Ty(), isSigned(type)));
    }
    if (type.kind == TypeKind::Object) {
      value = addressOfObject(value, type);
    }
    return emitMix(builder.CreatePtrToInt(value, builder.getInt64Ty()));
  }

  llvm::Value *emitPlainKey(llvm::Value *value, Type type) {
    Type plain = underlying(type);
    if (plain == Type::Number || plain == Type::Float32) {
      return builder.CreateFAdd(value, llvm::ConstantFP::get(value->getType(), 0.0));
    }
    if (!isMixed(plain) || !hasAlternative(plain, Type::Number)) {
      return value;
    }
    llvm::Value *isNumber = emitIsAlternative(value, plain, Type::Number);
    llvm::Value *number = builder.CreateSelect(isNumber, emitExtract(value, plain, Type::Number),
                                               llvm::ConstantFP::get(builder.getDoubleTy(), 0.0));
    number = builder.CreateFAdd(number, llvm::ConstantFP::get(builder.getDoubleTy(), 0.0));
    return builder.CreateSelect(isNumber, emitInject(number, Type::Number, plain), value);
  }

  llvm::Value *emitSame(llvm::Value *left, llvm::Value *right, Type type, Span span) {
    type = underlying(type);
    if (isMixed(type)) {
      return emitUnionEqual(left, right, type, span);
    }
    llvm::Value *isSame = emitComparison(BinaryOperator::Equal, type, left, right, span);
    if (type == Type::Number || type == Type::Float32) {
      llvm::Value *areMissing = builder.CreateAnd(builder.CreateFCmpUNO(left, left), builder.CreateFCmpUNO(right, right));
      isSame = builder.CreateOr(isSame, areMissing);
    }
    return isSame;
  }

  void emitForOf(const ForOfStatement &statement) {
    if (statement.source != nullptr) {
      emitIteration(statement);
      return;
    }
    Type type = statement.iterable->type;
    bool isText = type == Type::String;
    Span span = statement.iterable->span;
    std::vector<std::string> labels = std::exchange(pendingLabels, {});
    llvm::Value *object = emitExpression(*statement.iterable);
    scopes.emplace_back();
    if (ownsArray(*statement.iterable)) {
      Cleanup cleanup;
      cleanup.span = span;
      cleanup.type = type;
      cleanup.address = createTemporary(lowerType(type), "iterable");
      builder.CreateStore(object, cleanup.address);
      scopes.back().push_back(cleanup);
    }
    llvm::Value *position = createTemporary(builder.getInt64Ty(), "position");
    llvm::Value *step = createTemporary(builder.getInt64Ty(), "step");
    builder.CreateStore(builder.getInt64(0), position);
    builder.CreateStore(builder.getInt64(1), step);

    llvm::BasicBlock *conditionBlock = createBlock("condition");
    llvm::BasicBlock *bodyBlock = createBlock("body");
    llvm::BasicBlock *updateBlock = createBlock("update");
    llvm::BasicBlock *endBlock = createBlock("endloop");
    jumpTo(conditionBlock);
    Elements elements = emitElements(object, type, span);
    llvm::Value *index = builder.CreateLoad(builder.getInt64Ty(), position);
    builder.CreateCondBr(builder.CreateICmpULT(index, elements.length), bodyBlock, endBlock);
    builder.SetInsertPoint(bodyBlock);
    scopes.emplace_back();
    llvm::Value *local = declareLocal(*statement.variable, statement.nameSpan);
    if (isText) {
      llvm::Value *start = builder.CreateInBoundsGEP(builder.getInt8Ty(), elements.data, index);
      llvm::Value *width = callRuntime("mero_character_length", builder.getInt64Ty(),
                                       {start, builder.CreateSub(elements.length, index)});
      builder.CreateStore(width, step);
      llvm::Value *excess = builder.CreateSub(width, builder.getInt64(1));
      excess = builder.CreateSelect(builder.CreateICmpULT(excess, builder.getInt64(2)), excess, builder.getInt64(2));
      builder.CreateStore(createPair(start, builder.CreateOr(width, builder.CreateShl(excess, 32))), local);
    } else {
      llvm::Value *address = builder.CreateInBoundsGEP(lowerType(*type.element), elements.data, index);
      emitStore(emitLoad(address, *type.element, elementTag), local, *type.element);
    }
    loops.push_back({endBlock, updateBlock, scopes.size() - 1, labels});
    emitStatement(*statement.body);
    loops.pop_back();
    emitCleanups(scopes.size() - 1);
    scopes.pop_back();
    jumpTo(updateBlock);
    llvm::Value *current = builder.CreateLoad(builder.getInt64Ty(), position);
    llvm::Value *amount = builder.getInt64(1);
    if (isText) {
      amount = builder.CreateLoad(builder.getInt64Ty(), step);
    }
    builder.CreateStore(builder.CreateNUWAdd(current, amount), position);
    builder.CreateBr(conditionBlock);
    builder.SetInsertPoint(endBlock);
    emitCleanups(scopes.size() - 1);
    scopes.pop_back();
  }

  llvm::Value *textBytes(llvm::Value *text) {
    return builder.CreateAnd(builder.CreateExtractValue(text, 1), builder.getInt64(0xFFFFFFFF));
  }

  llvm::Value *textUnits(llvm::Value *text) {
    return builder.CreateSub(textBytes(text), builder.CreateLShr(builder.CreateExtractValue(text, 1), 32));
  }

  llvm::Value *packText(llvm::Value *text) {
    llvm::Value *data = builder.CreateExtractValue(text, 0);
    return createPair(data, callRuntime("mero_pack_text", builder.getInt64Ty(), {data, builder.CreateExtractValue(text, 1)}));
  }

  llvm::Value *packPart(llvm::Value *part, llvm::Value *whole) {
    llvm::Value *data = builder.CreateExtractValue(part, 0);
    return createPair(
        data, callRuntime("mero_pack_part", builder.getInt64Ty(), {data, builder.CreateExtractValue(part, 1), whole}));
  }

  llvm::Value *createPair(llvm::Value *data, llvm::Value *length) {
    llvm::Value *pair = builder.CreateInsertValue(llvm::PoisonValue::get(stringType), data, 0);
    return builder.CreateInsertValue(pair, length, 1);
  }

  llvm::Value *callArrayRuntime(const std::string &name, const std::vector<llvm::Value *> &arguments, Span span) {
    llvm::Value *array = callRuntimeAt(name, builder.getPtrTy(), arguments, span);
    llvm::cast<llvm::CallInst>(array)->getCalledFunction()->addRetAttrs(arrayAttributes());
    return array;
  }

  llvm::Value *headerField(llvm::Value *array, unsigned field) {
    return builder.CreateStructGEP(arrayType, array, field);
  }

  llvm::Value *loadHeader(llvm::Value *array, unsigned field) {
    llvm::LoadInst *load = builder.CreateLoad(arrayType->getElementType(field), headerField(array, field));
    load->setMetadata(llvm::LLVMContext::MD_tbaa, headerTag);
    if (field == LengthField) {
      load->setMetadata(llvm::LLVMContext::MD_range, lengthRange);
      if (tracksRaces() && !isInThreadLibrary()) {
        checkRace(array, false);
      }
    }
    return load;
  }

  bool isInThreadLibrary() const {
    return currentSource != nullptr && isThreadLibrary(currentSource->span.file);
  }

  void storeHeader(llvm::Value *value, llvm::Value *array, unsigned field) {
    if (field == LengthField && tracksRaces() && !isInThreadLibrary()) {
      checkRace(array, true);
    }
    builder.CreateStore(value, headerField(array, field))->setMetadata(llvm::LLVMContext::MD_tbaa, headerTag);
  }

  void emitLiveCheck(llvm::Value *memory, Span span) {
    if (isDebug() && !llvm::isa<llvm::Constant>(memory)) {
      callRuntimeAt("mero_check_memory", builder.getVoidTy(), {memory}, span);
    }
  }

  Elements emitElements(llvm::Value *object, Type type, Span span) {
    if (type.kind == TypeKind::FixedArray) {
      return {object, builder.getInt64(type.length)};
    }
    if (type.kind == TypeKind::Pointer) {
      emitLiveCheck(object, span);
      return {object, nullptr};
    }
    if (type.kind == TypeKind::Array) {
      emitLiveCheck(object, span);
      return {loadHeader(object, DataField), loadHeader(object, LengthField)};
    }
    llvm::Value *data = builder.CreateExtractValue(object, 0);
    emitLiveCheck(data, span);
    if (type == Type::String) {
      return {data, textBytes(object)};
    }
    return {data, builder.CreateExtractValue(object, 1)};
  }

  llvm::Value *emitPosition(const Expression &position, const std::string &purpose) {
    llvm::Value *value = emitExpression(position);
    if (isInteger(position.type)) {
      return builder.CreateIntCast(value, builder.getInt64Ty(), isSigned(position.type));
    }
    llvm::Value *whole =
        builder.CreateIntrinsic(llvm::Intrinsic::fptosi_sat, {builder.getInt64Ty(), value->getType()}, {value});
    if (!purpose.empty() && options.mode != BuildMode::ReleaseFast) {
      emitCheck(builder.CreateFCmpOEQ(builder.CreateSIToFP(whole, value->getType()), value),
                purpose + " must be a whole number", position.span);
    }
    return whole;
  }

  void emitBounds(llvm::Value *index, llvm::Value *length, Span span) {
    if (options.mode == BuildMode::ReleaseFast) {
      return;
    }
    emitGuard(builder.CreateICmpULT(index, length),
              [&]() { callRuntimeAt("mero_panic_bounds", builder.getVoidTy(), {index, length}, span); });
  }

  Place emitPlace(const Expression &target) {
    Place place;
    place.type = target.type;
    place.span = target.span;
    if (target.kind == ExpressionKind::Identifier) {
      place.address = addressOf(static_cast<const IdentifierExpression &>(target).variable);
      return place;
    }
    if (target.kind == ExpressionKind::Member) {
      const auto &member = static_cast<const MemberExpression &>(target);
      place.member = &member;
      place.objectType = member.object->type;
      place.object = emitExpression(*member.object);
      return place;
    }
    const auto &index = static_cast<const IndexExpression &>(target);
    ExpressionKind kind = index.object->kind;
    place.objectType = index.object->type;
    if (place.objectType.kind == TypeKind::FixedArray &&
        (kind == ExpressionKind::Identifier || kind == ExpressionKind::Index || isStoredMember(*index.object))) {
      place.base = std::make_unique<Place>(emitPlace(*index.object));
    } else {
      place.object = emitExpression(*index.object);
    }
    place.index = emitPosition(*index.index, "an index");
    return place;
  }

  llvm::Value *emitAddress(const Place &place) {
    if (place.address != nullptr) {
      return place.address;
    }
    if (place.member != nullptr) {
      return memberAddress(place.object, place.objectType, place.member->property, place.span);
    }
    llvm::Value *object = place.object;
    if (place.base) {
      object = emitAddress(*place.base);
    }
    Elements elements = emitElements(object, place.objectType, place.span);
    if (elements.length != nullptr) {
      emitBounds(place.index, elements.length, place.span);
    }
    llvm::Type *element = builder.getInt8Ty();
    if (place.objectType != Type::String) {
      element = lowerType(*place.objectType.element);
    }
    return builder.CreateInBoundsGEP(element, elements.data, place.index);
  }

  llvm::MDNode *tagOf(const Place &place) const {
    if (place.address != nullptr) {
      return nullptr;
    }
    if (isRaw(place)) {
      return nullptr;
    }
    if (place.member != nullptr) {
      return fieldTag;
    }
    return elementTag;
  }

  static bool isRaw(const Place &place) {
    return place.objectType.kind == TypeKind::Pointer || isStruct(place.objectType) ||
           (place.base != nullptr && isRaw(*place.base));
  }

  static bool isStoredMember(const Expression &expression) {
    if (expression.kind != ExpressionKind::Member) {
      return false;
    }
    const auto &member = static_cast<const MemberExpression &>(expression);
    return member.getter == nullptr && member.object->type.kind == TypeKind::Object;
  }

  llvm::Value *readPlace(const Place &place) {
    if (place.member != nullptr && place.member->getter != nullptr) {
      emitLiveCheck(place.object, place.span);
      callSpan = place.span;
      return emitMethod(*place.member->getter, place.object, {}, 0);
    }
    return emitLoad(emitAddress(place), place.type, tagOf(place));
  }

  void writePlace(const Place &place, llvm::Value *value) {
    if (place.member != nullptr && place.member->setter != nullptr) {
      emitLiveCheck(place.object, place.span);
      callSpan = place.span;
      emitMethod(*place.member->setter, place.object, {emitCopy(value, place.type)}, 1);
      return;
    }
    emitStore(value, emitAddress(place), place.type, tagOf(place));
  }

  llvm::Value *emitCharacter(const IndexExpression &index) {
    llvm::Value *text = emitExpression(*index.object);
    Elements elements = emitElements(text, Type::String, index.object->span);
    llvm::Value *position = emitPosition(*index.index, "an index");
    if (program.isLibrary(index.span.file)) {
      emitBounds(position, elements.length, index.span);
      return createPair(builder.CreateInBoundsGEP(builder.getInt8Ty(), elements.data, position), builder.getInt64(1));
    }
    emitBounds(position, textUnits(text), index.span);
    llvm::BasicBlock *plainBlock = createBlock("plain");
    llvm::BasicBlock *wideBlock = createBlock("wide");
    llvm::BasicBlock *endBlock = createBlock("endcharacter");
    builder.CreateCondBr(hasPlainText(text), plainBlock, wideBlock, llvm::MDBuilder(context).createLikelyBranchWeights());
    builder.SetInsertPoint(plainBlock);
    llvm::Value *plain =
        createPair(builder.CreateInBoundsGEP(builder.getInt8Ty(), elements.data, position), builder.getInt64(1));
    jumpTo(endBlock);
    builder.SetInsertPoint(wideBlock);
    llvm::Value *wide = callRuntime("mero_slice_text", stringType,
                                    {elements.data, builder.CreateExtractValue(text, 1), position,
                                     builder.CreateAdd(position, builder.getInt64(1))});
    jumpTo(endBlock);
    llvm::PHINode *result = builder.CreatePHI(stringType, 2);
    result->addIncoming(plain, plainBlock);
    result->addIncoming(wide, wideBlock);
    return result;
  }

  llvm::Value *hasPlainText(llvm::Value *text) {
    return builder.CreateICmpULT(builder.CreateExtractValue(text, 1), builder.getInt64(0x100000000));
  }

  llvm::Value *emitIndex(const IndexExpression &index) {
    if (index.object->type.kind == TypeKind::Tuple) {
      return builder.CreateExtractValue(emitExpression(*index.object),
                                        static_cast<unsigned>(index.index->constant->integer));
    }
    if (index.object->type == Type::String) {
      return emitCharacter(index);
    }
    Place place = emitPlace(index);
    llvm::Value *address = emitAddress(place);
    return emitLoad(address, index.type, tagOf(place));
  }

  llvm::Value *emitArray(const ArrayExpression &array) {
    if (array.type.kind == TypeKind::Tuple) {
      llvm::Value *tuple = llvm::PoisonValue::get(lowerType(array.type));
      unsigned count = static_cast<unsigned>(array.elements.size());
      for (unsigned index = 0; index < count; index++) {
        unsigned position = index;
        if (array.isReversed) {
          position = count - 1 - index;
        }
        tuple = builder.CreateInsertValue(tuple, emitExpression(*array.elements[position]), position);
      }
      return tuple;
    }
    Type element = *array.type.element;
    for (const ExpressionPointer &value : array.elements) {
      if (value->kind == ExpressionKind::Spread) {
        return emitSpreadArray(array);
      }
    }
    std::vector<llvm::Value *> values;
    for (const ExpressionPointer &value : array.elements) {
      values.push_back(emitExpression(*value));
    }
    llvm::Value *result = nullptr;
    llvm::Value *data = nullptr;
    if (array.type.kind == TypeKind::FixedArray) {
      result = createTemporary(lowerType(array.type), "literal");
      data = result;
    } else {
      result = callArrayRuntime("mero_create_array",
                                {builder.getInt64(values.size()), builder.getInt64(sizeOf(element))}, array.span);
      if (values.empty()) {
        return result;
      }
      data = loadHeader(result, DataField);
    }
    for (size_t index = 0; index < values.size(); index++) {
      llvm::Value *address = builder.CreateConstInBoundsGEP1_64(lowerType(element), data, index);
      emitStore(values[index], address, element, elementTag);
    }
    return result;
  }

  llvm::Value *emitCached(const NewExpression &expression) {
    auto *slot = new llvm::GlobalVariable(module, builder.getPtrTy(), false, llvm::GlobalValue::InternalLinkage,
                                          llvm::ConstantPointerNull::get(builder.getPtrTy()), "pattern");
#ifndef __EMSCRIPTEN__
    slot->setThreadLocal(program.usesThreads);
#endif
    llvm::Value *known = builder.CreateLoad(builder.getPtrTy(), slot);
    llvm::BasicBlock *createBlockStart = createBlock("createpattern");
    llvm::BasicBlock *readyBlock = createBlock("patternready");
    builder.CreateCondBr(builder.CreateIsNull(known), createBlockStart, readyBlock);
    builder.SetInsertPoint(createBlockStart);
    llvm::Value *previous = callRuntime("mero_enter_permanent", builder.getPtrTy(), {});
    builder.CreateStore(emitNewObject(expression), slot);
    callRuntime("mero_leave_permanent", builder.getVoidTy(), {previous});
    builder.CreateBr(readyBlock);
    builder.SetInsertPoint(readyBlock);
    llvm::Value *object = builder.CreateLoad(builder.getPtrTy(), slot);
    emitStore(llvm::ConstantFP::get(builder.getDoubleTy(), 0), fieldAddress(object, expression.type, "lastIndex"),
              Type::Number, fieldTag);
    return object;
  }

  llvm::Value *emitNew(const NewExpression &expression) {
    if (expression.isCached) {
      return emitCached(expression);
    }
    if (expression.type.kind == TypeKind::Object) {
      return emitNewObject(expression);
    }
    if (expression.type.kind == TypeKind::Pointer) {
      llvm::Value *count = builder.getInt64(1);
      if (!expression.arguments.empty()) {
        count = emitPosition(*expression.arguments[0], "a count");
      }
      return callRuntimeAt("mero_create_pointer", builder.getPtrTy(),
                           {count, builder.getInt64(sizeOf(*expression.type.element))}, expression.span);
    }
    if (expression.type.kind == TypeKind::FixedArray) {
      llvm::Value *result = createTemporary(lowerType(expression.type), "zeroed");
      builder.CreateMemSet(result, builder.getInt8(0), sizeOf(expression.type),
                           module.getDataLayout().getABITypeAlign(lowerType(expression.type)));
      return result;
    }
    llvm::Value *length = emitPosition(*expression.arguments[0], "a length");
    return callArrayRuntime("mero_new_array", {length, builder.getInt64(sizeOf(*expression.type.element))},
                            expression.span);
  }

  void collectParts(const Expression &expression, std::vector<Part> &parts) {
    if (expression.type == Type::String && expression.kind == ExpressionKind::Template) {
      for (const ExpressionPointer &part : static_cast<const TemplateExpression &>(expression).parts) {
        collectParts(*part, parts);
      }
      return;
    }
    if (expression.type == Type::String && expression.kind == ExpressionKind::Binary) {
      const auto &binary = static_cast<const BinaryExpression &>(expression);
      collectParts(*binary.left, parts);
      collectParts(*binary.right, parts);
      return;
    }
    if (expression.kind == ExpressionKind::Call) {
      const auto &call = static_cast<const CallExpression &>(expression);
      if (call.builtin == Builtin::ToString) {
        collectParts(*call.arguments[0], parts);
        return;
      }
    }
    llvm::Value *value = emitExpression(expression);
    if (expression.type == Type::String) {
      emitLiveCheck(builder.CreateExtractValue(value, 0), expression.span);
    }
    parts.push_back({value, expression.type, ownsTemporary(expression), expression.span});
    if (parts.back().isTemporary) {
      holdValue(value, expression.type, expression.span);
    }
  }

  void releaseTemporaries(const std::vector<Part> &parts) {
    for (const Part &part : parts) {
      if (part.isTemporary) {
        emitFree(part.value, part.type, part.span);
      }
    }
  }

  static PartKind partKind(Type type) {
    if (type == Type::String) {
      return PartKind::String;
    }
    if (type == Type::Number) {
      return PartKind::Number;
    }
    if (type == Type::Float32) {
      return PartKind::Float32;
    }
    if (type == Type::Boolean) {
      return PartKind::Boolean;
    }
    if (isSigned(type)) {
      return PartKind::Signed;
    }
    return PartKind::Unsigned;
  }

  void storePart(const Part &part, llvm::Value *address) {
    if (isNullish(part.type)) {
      storePart({emitString(typeName(part.type)), Type::String, false, part.span}, address);
      return;
    }
    if (isMixed(part.type)) {
      forEachAlternative(part.value, part.type, [&](Type member, llvm::Value *value) {
        storePart({value, underlying(member), false, part.span}, address);
      });
      return;
    }
    llvm::Value *value = part.value;
    if (part.type == Type::Boolean || isInteger(part.type)) {
      value = builder.CreateIntCast(value, builder.getInt64Ty(), isSigned(part.type));
    }
    builder.CreateStore(builder.getInt64(static_cast<uint64_t>(partKind(part.type))), address);
    builder.CreateStore(value, builder.CreateStructGEP(partType, address, 1));
  }

  llvm::Value *emitJoin(const std::vector<Part> &parts, Span span) {
    llvm::Value *storageAddress = createTemporary(llvm::ArrayType::get(partType, parts.size()), "parts");
    for (size_t index = 0; index < parts.size(); index++) {
      storePart(parts[index], builder.CreateConstInBoundsGEP1_64(partType, storageAddress, index));
    }
    llvm::Value *result =
        callRuntimeAt("mero_join", stringType, {storageAddress, builder.getInt64(parts.size())}, span);
    releaseTemporaries(parts);
    return result;
  }

  llvm::Value *emitJoined(const Expression &expression) {
    std::vector<Part> parts;
    size_t mark = scopes.back().size();
    collectParts(expression, parts);
    dropHolds(mark);
    return emitJoin(parts, expression.span);
  }

  void emitFree(llvm::Value *value, Type type, Span span) {
    if (isMixed(type)) {
      forEachAlternative(value, type, [&](Type member, llvm::Value *inner) {
        if (!isNullish(member)) {
          emitFree(inner, member, span);
        }
      });
      return;
    }
    if (type == Type::String) {
      callRuntimeAt("mero_free_string", builder.getVoidTy(),
                    {builder.CreateExtractValue(value, 0), textBytes(value)}, span);
    } else if (type == Type::Allocator) {
      callRuntimeAt("mero_free_arena", builder.getVoidTy(), {value}, span);
    } else if (type.kind == TypeKind::Function) {
      callRuntimeAt("mero_free_closure", builder.getVoidTy(), {builder.CreateExtractValue(value, 1)}, span);
    } else if (type.kind == TypeKind::Pointer) {
      callRuntimeAt("mero_free_object", builder.getVoidTy(), {value}, span);
    } else if (type.kind == TypeKind::Object) {
      emitFreeObject(value, type, span);
    } else {
      callRuntimeAt("mero_free_array", builder.getVoidTy(), {value}, span);
    }
  }

  llvm::Value *emitNatural(llvm::Value *value, Type type) {
    if (isInteger(type)) {
      return builder.CreateIntCast(value, lowerType(type), true);
    }
    return builder.CreateSIToFP(value, lowerType(type));
  }

  llvm::Value *emitPush(const CallExpression &call) {
    Type type = call.arguments[0]->type;
    Type element = *type.element;
    llvm::Value *array = emitExpression(*call.arguments[0]);
    std::vector<llvm::Value *> values;
    for (size_t index = 1; index < call.arguments.size(); index++) {
      values.push_back(emitExpression(*call.arguments[index]));
    }
    emitLiveCheck(array, call.span);
    llvm::Value *length = nullptr;
    for (llvm::Value *value : values) {
      length = loadHeader(array, LengthField);
      llvm::BasicBlock *growBlock = createBlock("grow");
      llvm::BasicBlock *readyBlock = createBlock("ready");
      llvm::Value *isFull = builder.CreateICmpEQ(length, loadHeader(array, CapacityField));
      builder.CreateCondBr(isFull, growBlock, readyBlock, llvm::MDBuilder(context).createUnlikelyBranchWeights());
      builder.SetInsertPoint(growBlock);
      callRuntimeAt("mero_grow_array", builder.getVoidTy(), {array, builder.getInt64(sizeOf(element))}, call.span);
      jumpTo(readyBlock);
      llvm::Value *address = builder.CreateInBoundsGEP(lowerType(element), loadHeader(array, DataField), length);
      emitStore(value, address, element, elementTag);
      length = builder.CreateNUWAdd(length, builder.getInt64(1));
      storeHeader(length, array, LengthField);
    }
    return emitNatural(length, call.type);
  }

  llvm::Value *emitPop(const CallExpression &call) {
    llvm::Value *array = emitExpression(*call.arguments[0]);
    Elements elements = emitElements(array, call.arguments[0]->type, call.span);
    emitCheck(builder.CreateICmpNE(elements.length, builder.getInt64(0)), "pop from an empty array", call.span);
    llvm::Value *length = builder.CreateSub(elements.length, builder.getInt64(1));
    llvm::Value *address = builder.CreateInBoundsGEP(lowerType(call.type), elements.data, length);
    llvm::Value *value = emitCopy(emitLoad(address, call.type, elementTag), call.type);
    storeHeader(length, array, LengthField);
    return value;
  }

  llvm::Value *emitBuiltin(const CallExpression &call) {
    if (call.builtin >= Builtin::Map) {
      return emitCallbackMethod(call);
    }
    if (call.builtin == Builtin::Join && ownsArray(*call.arguments[0])) {
      temporaryArrays.push_back(nullptr);
      llvm::Value *result = emitPlainBuiltin(call);
      freeList(temporaryArrays.back(), *call.arguments[0], ownsElements(*call.arguments[0]));
      temporaryArrays.pop_back();
      return result;
    }
    return emitPlainBuiltin(call);
  }

  std::vector<llvm::Value *> temporaryArrays;
  std::unordered_map<const Expression *, llvm::Value *> viewedArrays;
  std::vector<llvm::BasicBlock *> chainExits;

  llvm::Value *emitPlainBuiltin(const CallExpression &call) {
    if (call.builtin == Builtin::ToString) {
      return emitJoined(call);
    }
    if (call.builtin >= Builtin::PointerCast && call.builtin <= Builtin::PointerCopy) {
      return emitPointerMethod(call);
    }
    if (call.builtin == Builtin::Push) {
      return emitPush(call);
    }
    if (call.builtin == Builtin::Pop) {
      return emitPop(call);
    }
    if (call.builtin == Builtin::ParkTask) {
      callRuntime("mero_park_task", builder.getVoidTy(), {});
      emitSuspend(false);
      return nullptr;
    }
    const std::vector<ExpressionPointer> &arguments = call.arguments;
    llvm::Type *nothing = builder.getVoidTy();
    llvm::Type *pointer = builder.getPtrTy();
    if (call.builtin == Builtin::CreateArena) {
      return callRuntimeAt("mero_create_arena", pointer, {}, call.span);
    }
    if (call.builtin == Builtin::GetAllocator) {
      return callRuntime("mero_get_allocator", pointer, {});
    }
    llvm::Value *first = emitExpression(*arguments[0]);
    Type type = arguments[0]->type;
    if (call.builtin == Builtin::Join && !temporaryArrays.empty() && temporaryArrays.back() == nullptr) {
      temporaryArrays.back() = first;
    }
    if (call.builtin == Builtin::Free) {
      emitFree(first, type, call.span);
      return nullptr;
    }
    if (call.builtin == Builtin::ErrorPlace) {
      llvm::Value *error = emitExpression(*call.arguments[0]);
      Type type = objectOf(program.errorClass->shape);
      return callRuntime("mero_error_place", stringType,
                         {emitLoad(fieldAddress(error, type, "%line"), Type::Number32, fieldTag),
                          emitLoad(fieldAddress(error, type, "%column"), Type::Number32, fieldTag)});
    }
    if (call.builtin == Builtin::CopyErrorText) {
      llvm::Value *copy = callRuntimeAt("mero_copy_error_text", stringType,
                                        {builder.CreateExtractValue(first, 0), textBytes(first)}, call.span);
      return createPair(builder.CreateExtractValue(copy, 0), builder.CreateExtractValue(first, 1));
    }
    if (call.builtin == Builtin::HashValue) {
      llvm::Value *hash = builder.CreateLShr(emitHash(first, type), 32);
      return builder.CreateOr(builder.CreateTrunc(hash, builder.getInt32Ty()), builder.getInt32(1));
    }
    if (call.builtin >= Builtin::ResumeGenerator && call.builtin <= Builtin::DestroyGenerator) {
      return emitGeneratorCall(call, first, type);
    }
    if (call.builtin == Builtin::TaskOf) {
      return builder.CreatePtrToInt(taskOf(first, type), builder.getInt64Ty());
    }
    if (call.builtin == Builtin::AddressOf) {
      return builder.CreatePtrToInt(first, builder.getInt64Ty());
    }
    if (call.builtin == Builtin::PlainKey) {
      return emitPlainKey(first, type);
    }
    if (call.builtin == Builtin::SameValue) {
      return emitSame(first, emitExpression(*arguments[1]), type, call.span);
    }
    if (call.builtin == Builtin::ResetArena) {
      return callRuntimeAt("mero_reset_arena", nothing, {first}, call.span);
    }
    if (call.builtin == Builtin::SetAllocator) {
      return callRuntimeAt("mero_set_allocator", pointer, {first}, call.span);
    }

    Finishers finishers;
    bool isOwned = ownsTemporary(*arguments[0]);
    if (isOwned) {
      addFinisher(finishers, [this, first, &call]() { emitFree(first, Type::String, call.span); });
    }
    llvm::Value *result = emitOperation(call, first, finishers);
    if (isOwned && isTextView(call)) {
      result = keepText(result, call.span);
    }
    finish(finishers);
    return result;
  }

  llvm::Value *emitOperation(const CallExpression &call, llvm::Value *first, Finishers &finishers) {
    const std::vector<ExpressionPointer> &arguments = call.arguments;
    Type type = arguments[0]->type;
    llvm::Type *wide = builder.getInt64Ty();
    std::vector<llvm::Value *> values;
    bool takesPositions = call.builtin == Builtin::Slice || call.builtin == Builtin::View;
    for (size_t index = 1; index < arguments.size(); index++) {
      if (call.builtin == Builtin::CharCodeAt) {
        values.push_back(emitPosition(*arguments[index], ""));
      } else if (takesPositions || (call.builtin == Builtin::IndexOf && index == 2)) {
        values.push_back(emitPosition(*arguments[index], ""));
      } else {
        llvm::Value *text = emitExpression(*arguments[index]);
        if (ownsTemporary(*arguments[index])) {
          addFinisher(finishers, [this, text, &call, index]() {
            emitFree(text, Type::String, call.arguments[index]->span);
          });
        }
        llvm::Value *data = builder.CreateExtractValue(text, 0);
        emitLiveCheck(data, arguments[index]->span);
        values.push_back(data);
        values.push_back(textBytes(text));
      }
    }
    Elements elements = emitElements(first, type, call.span);
    bool countsUnits = type == Type::String && !program.isLibrary(call.span.file);
    if (call.builtin == Builtin::CharCodeAt && countsUnits) {
      return emitUnit(call, first, elements, values[0]);
    }
    if (call.builtin == Builtin::CharCodeAt) {
      emitBounds(values[0], elements.length, call.span);
      llvm::Value *address = builder.CreateInBoundsGEP(builder.getInt8Ty(), elements.data, values[0]);
      llvm::LoadInst *load = builder.CreateLoad(builder.getInt8Ty(), address);
      load->setMetadata(llvm::LLVMContext::MD_tbaa, elementTag);
      return emitNatural(builder.CreateZExt(load, wide), call.type);
    }
    llvm::Value *packed = nullptr;
    if (type == Type::String) {
      packed = builder.CreateExtractValue(first, 1);
    }
    std::vector<llvm::Value *> operands = {elements.data, elements.length};
    switch (call.builtin) {
    case Builtin::Slice:
    case Builtin::View: {
      uint64_t elementSize = 1;
      if (call.builtin == Builtin::View) {
        elementSize = sizeOf(*type.element);
      }
      operands.push_back(builder.getInt64(elementSize));
      if (values.empty()) {
        values.push_back(builder.getInt64(0));
      }
      if (values.size() == 1) {
        values.push_back(builder.getInt64(static_cast<uint64_t>(std::numeric_limits<int64_t>::max())));
      }
      operands.insert(operands.end(), values.begin(), values.end());
      if (call.builtin == Builtin::Slice && countsUnits) {
        return callRuntime("mero_slice_text", stringType, {elements.data, packed, values[0], values[1]});
      }
      llvm::Value *view = callRuntime("mero_view", stringType, operands);
      if (call.builtin == Builtin::Slice) {
        return packPart(view, packed);
      }
      return view;
    }
    case Builtin::Trim:
      return packPart(callRuntime("mero_trim", stringType, operands), packed);
    case Builtin::ToNumber:
      return callRuntime("mero_parse_number", builder.getDoubleTy(), operands);
    case Builtin::Split:
      operands.insert(operands.end(), values.begin(), values.end());
      operands.push_back(builder.getInt32(ownsTemporary(*arguments[0])));
      return callArrayRuntime("mero_split", operands, call.span);
    case Builtin::Replace:
      operands.insert(operands.end(), values.begin(), values.end());
      return packText(callRuntimeAt("mero_replace", stringType, operands, call.span));
    case Builtin::IndexOf:
    case Builtin::Includes: {
      if (values.size() == 2) {
        values.push_back(builder.getInt64(0));
      }
      operands.insert(operands.end(), values.begin(), values.end());
      std::string name = "mero_index_of";
      if (call.builtin == Builtin::IndexOf && countsUnits) {
        name = "mero_find_text";
        operands[1] = packed;
      }
      llvm::Value *position = callRuntime(name, wide, operands);
      if (call.builtin == Builtin::Includes) {
        return builder.CreateICmpSGE(position, builder.getInt64(0));
      }
      return emitNatural(position, call.type);
    }
    case Builtin::StartsWith:
    case Builtin::EndsWith: {
      std::string name = "mero_starts_with";
      if (call.builtin == Builtin::EndsWith) {
        name = "mero_ends_with";
      }
      operands.insert(operands.end(), values.begin(), values.end());
      return builder.CreateICmpNE(callRuntime(name, builder.getInt32Ty(), operands), builder.getInt32(0));
    }
    case Builtin::Join: {
      if (values.empty()) {
        values.push_back(builder.CreateGlobalString(","));
        values.push_back(builder.getInt64(1));
      }
      operands.push_back(builder.getInt32(static_cast<uint32_t>(partKind(*type.element))));
      operands.push_back(builder.getInt32(static_cast<uint32_t>(sizeOf(*type.element))));
      operands.insert(operands.end(), values.begin(), values.end());
      return callRuntimeAt("mero_join_array", stringType, operands, call.span);
    }
    default:
      throw std::runtime_error("internal compiler error: unexpected built-in function");
    }
  }

  llvm::Value *emitUnit(const CallExpression &call, llvm::Value *text, const Elements &elements, llvm::Value *index) {
    llvm::Type *wide = builder.getInt64Ty();
    bool isWhole = isInteger(call.type);
    llvm::BasicBlock *plainBlock = createBlock("plain");
    llvm::BasicBlock *wideBlock = createBlock("wide");
    llvm::BasicBlock *endBlock = createBlock("endunit");
    llvm::Value *isInside = builder.CreateICmpULT(index, elements.length);
    builder.CreateCondBr(builder.CreateAnd(isInside, hasPlainText(text)), plainBlock, wideBlock,
                         llvm::MDBuilder(context).createLikelyBranchWeights());
    builder.SetInsertPoint(plainBlock);
    llvm::LoadInst *load =
        builder.CreateLoad(builder.getInt8Ty(), builder.CreateInBoundsGEP(builder.getInt8Ty(), elements.data, index));
    load->setMetadata(llvm::LLVMContext::MD_tbaa, elementTag);
    llvm::Value *plain = emitNatural(builder.CreateZExt(load, wide), call.type);
    jumpTo(endBlock);
    builder.SetInsertPoint(wideBlock);
    if (isWhole) {
      emitBounds(index, textUnits(text), call.span);
    }
    llvm::Value *unit =
        callRuntime("mero_unit_at", wide, {elements.data, builder.CreateExtractValue(text, 1), index});
    llvm::Value *found = emitNatural(unit, call.type);
    if (!isWhole) {
      found = builder.CreateSelect(builder.CreateICmpSLT(unit, builder.getInt64(0)),
                                   llvm::ConstantFP::getNaN(lowerType(call.type)), found);
    }
    llvm::BasicBlock *foundBlock = builder.GetInsertBlock();
    jumpTo(endBlock);
    llvm::PHINode *result = builder.CreatePHI(lowerType(call.type), 2);
    result->addIncoming(plain, plainBlock);
    result->addIncoming(found, foundBlock);
    return result;
  }

  void emitVariables(const VariableStatement &statement) {
    std::vector<std::pair<llvm::Value *, const Declarator *>> temporaries;
    std::vector<size_t> holds;
    for (const Declarator &declarator : statement.declarators) {
      const Variable *variable = declarator.variable;
      llvm::Value *value = nullptr;
      if (declarator.initializer) {
        value = emitExpression(*declarator.initializer);
      }
      if (!variable->isGlobal && !variable->isHoisted) {
        declareLocal(*variable, declarator.span);
      }
      if (value == nullptr) {
        continue;
      }
      emitStore(value, addressOf(variable), variable->type);
      if (declarator.isTemporary && ownsArray(*declarator.initializer)) {
        temporaries.emplace_back(value, &declarator);
        holds.push_back(holdValue(value, variable->type, declarator.span));
      }
      if (variable->isUsing) {
        Cleanup cleanup;
        cleanup.variable = variable;
        cleanup.span = declarator.span;
        scopes.back().push_back(cleanup);
      }
    }
    for (size_t position : holds) {
      scopes.back()[position].action = [](llvm::Value *) {};
    }
    if (statement.declarators.size() > 1) {
      for (const auto &[value, declarator] : temporaries) {
        emitFree(value, declarator->variable->type, declarator->span);
      }
    }
  }

  void emitIf(const IfStatement &statement) {
    llvm::BasicBlock *thenBlock = createBlock("then");
    llvm::BasicBlock *endBlock = createBlock("endif");
    llvm::BasicBlock *elseBlock = endBlock;
    if (statement.whenFalse) {
      elseBlock = createBlock("else");
    }
    builder.CreateCondBr(emitCondition(*statement.condition), thenBlock, elseBlock);
    builder.SetInsertPoint(thenBlock);
    emitStatement(*statement.whenTrue);
    builder.CreateBr(endBlock);
    if (statement.whenFalse) {
      builder.SetInsertPoint(elseBlock);
      emitStatement(*statement.whenFalse);
      builder.CreateBr(endBlock);
    }
    builder.SetInsertPoint(endBlock);
  }

  void emitWhile(const WhileStatement &statement) {
    std::vector<std::string> labels = std::exchange(pendingLabels, {});
    llvm::BasicBlock *conditionBlock = createBlock("condition");
    llvm::BasicBlock *bodyBlock = createBlock("body");
    llvm::BasicBlock *endBlock = createBlock("endloop");
    if (statement.kind == StatementKind::While) {
      builder.CreateBr(conditionBlock);
    } else {
      builder.CreateBr(bodyBlock);
    }
    builder.SetInsertPoint(conditionBlock);
    builder.CreateCondBr(emitCondition(*statement.condition), bodyBlock, endBlock);
    builder.SetInsertPoint(bodyBlock);
    loops.push_back({endBlock, conditionBlock, scopes.size(), labels});
    emitStatement(*statement.body);
    loops.pop_back();
    builder.CreateBr(conditionBlock);
    builder.SetInsertPoint(endBlock);
  }

  void emitFor(const ForStatement &statement) {
    std::vector<std::string> labels = std::exchange(pendingLabels, {});
    scopes.emplace_back();
    if (statement.initializer) {
      emitStatement(*statement.initializer);
    }
    llvm::BasicBlock *conditionBlock = createBlock("condition");
    llvm::BasicBlock *bodyBlock = createBlock("body");
    llvm::BasicBlock *updateBlock = createBlock("update");
    llvm::BasicBlock *endBlock = createBlock("endloop");
    jumpTo(conditionBlock);
    if (statement.condition) {
      builder.CreateCondBr(emitCondition(*statement.condition), bodyBlock, endBlock);
    } else {
      builder.CreateBr(bodyBlock);
    }
    builder.SetInsertPoint(bodyBlock);
    loops.push_back({endBlock, updateBlock, scopes.size(), labels});
    emitStatement(*statement.body);
    loops.pop_back();
    jumpTo(updateBlock);
    if (statement.initializer && statement.initializer->kind == StatementKind::Variable) {
      renewBoxes(static_cast<const VariableStatement &>(*statement.initializer));
    }
    if (statement.update) {
      emitExpression(*statement.update);
    }
    builder.CreateBr(conditionBlock);
    builder.SetInsertPoint(endBlock);
    emitCleanups(scopes.size() - 1);
    scopes.pop_back();
  }

  void renewBoxes(const VariableStatement &statement) {
    for (const Declarator &declarator : statement.declarators) {
      const Variable *variable = declarator.variable;
      if (!variable->isBoxed || variable->isHoisted) {
        continue;
      }
      llvm::Value *address = slots.at(variable).address;
      llvm::Value *previous = builder.CreateLoad(builder.getPtrTy(), address);
      llvm::Value *next = createBox(variable->type, declarator.span);
      emitStore(emitLoad(boxValue(previous, variable->type), variable->type), boxValue(next, variable->type),
                variable->type);
      builder.CreateStore(next, address);
      callRuntimeAt("mero_release_box", builder.getVoidTy(), {previous}, declarator.span);
    }
  }

  void emitReturn(const ReturnStatement &statement) {
    llvm::Value *value = nullptr;
    if (statement.value) {
      value = emitExpression(*statement.value);
    }
    if (generator) {
      if (value != nullptr) {
        emitStore(value, generatorField("result"), statement.value->type, fieldTag);
      }
      emitCleanups(0);
      builder.CreateBr(generator->finalBlock);
      startUnreachableBlock();
      return;
    }
    if (resultAddress != nullptr) {
      emitStore(value, resultAddress, statement.value->type);
      value = nullptr;
    }
    emitCleanups(0);
    emitSuccess(value);
    startUnreachableBlock();
  }

  void emitGuard(llvm::Value *isValid, const std::function<void()> &emitPanic) {
    llvm::BasicBlock *panicBlock = createBlock("panic");
    llvm::BasicBlock *validBlock = createBlock("valid");
    builder.CreateCondBr(isValid, validBlock, panicBlock);
    builder.SetInsertPoint(panicBlock);
    emitPanic();
    auto *call = llvm::cast<llvm::CallInst>(&panicBlock->back());
    call->getCalledFunction()->addFnAttr(llvm::Attribute::NoReturn);
    call->getCalledFunction()->addFnAttr(llvm::Attribute::Cold);
    builder.CreateUnreachable();
    builder.SetInsertPoint(validBlock);
  }

  void emitCheck(llvm::Value *isValid, const std::string &message, Span span) {
    emitGuard(isValid, [&]() {
      callRuntimeAt("mero_panic", builder.getVoidTy(), {builder.CreateGlobalString(message)}, span);
    });
  }

  llvm::Value *emitTruthiness(llvm::Value *value, Type type) {
    type = underlying(type);
    if (isMixed(type)) {
      llvm::Value *result = builder.getFalse();
      for (Type member : storedAlternatives(type)) {
        if (!isNullish(member)) {
          llvm::Value *isTrue = emitTruthiness(emitExtract(value, type, member), member);
          result = builder.CreateOr(result, builder.CreateAnd(emitIsAlternative(value, type, member), isTrue));
        }
      }
      return result;
    }
    if (type == Type::Boolean) {
      return value;
    }
    if (type == Type::String) {
      return builder.CreateICmpNE(builder.CreateExtractValue(value, 1), builder.getInt64(0));
    }
    if (isSequence(type) || type.kind == TypeKind::Tuple || type == Type::Allocator || type.kind == TypeKind::Object ||
        type.kind == TypeKind::Function) {
      return builder.getTrue();
    }
    llvm::Value *zero = llvm::Constant::getNullValue(value->getType());
    if (isInteger(type)) {
      return builder.CreateICmpNE(value, zero);
    }
    return builder.CreateFCmpONE(value, zero);
  }

  llvm::Value *emitCondition(const Expression &condition) {
    return emitTruthiness(emitExpression(condition), condition.type);
  }

  llvm::Value *emitConstant(const NumericConstant &constant, Type type) {
    type = underlying(type);
    if (isInteger(type)) {
      return llvm::ConstantInt::get(lowerType(type), static_cast<uint64_t>(constant.integer), isSigned(type));
    }
    return llvm::ConstantFP::get(lowerType(type), constant.value);
  }

  llvm::Value *emitExpression(const Expression &expression) {
    PlaceGuard place(*this, expression.span);
    Span outer = std::exchange(accessSpan, expression.span);
    llvm::Value *value = emitPlainExpression(expression);
    accessSpan = outer;
    return value;
  }

  llvm::Value *emitPlainExpression(const Expression &expression) {
    if (expression.constant) {
      return emitConstant(*expression.constant, expression.type);
    }
    switch (expression.kind) {
    case ExpressionKind::Boolean:
      return builder.getInt1(static_cast<const BooleanExpression &>(expression).value);
    case ExpressionKind::String:
      return emitString(static_cast<const StringExpression &>(expression).value);
    case ExpressionKind::Identifier: {
      const auto &identifier = static_cast<const IdentifierExpression &>(expression);
      if (identifier.function != nullptr) {
        return emitFunctionValue(*identifier.function, identifier.span);
      }
      const Variable *variable = identifier.variable;
      if (variable->constant) {
        return emitConstant(*variable->constant, variable->type);
      }
      return emitLoad(addressOf(variable), variable->type);
    }
    case ExpressionKind::Unary:
      return emitUnary(static_cast<const UnaryExpression &>(expression));
    case ExpressionKind::Binary: {
      const auto &binary = static_cast<const BinaryExpression &>(expression);
      if (binary.type == Type::String) {
        return emitJoined(binary);
      }
      if (binary.operation == BinaryOperator::Equal || binary.operation == BinaryOperator::NotEqual) {
        if (llvm::Value *isSame = emitMixedEquality(binary)) {
          if (binary.operation == BinaryOperator::NotEqual) {
            return builder.CreateNot(isSame);
          }
          return isSame;
        }
      }
      size_t mark = scopes.back().size();
      llvm::Value *left = emitExpression(*binary.left);
      if (ownsTemporary(*binary.left)) {
        holdValue(left, Type::String, binary.left->span);
      }
      llvm::Value *right = emitExpression(*binary.right);
      dropHolds(mark);
      llvm::Value *result = emitBinary(binary.operation, binary.left->type, left, right, binary.span);
      for (const auto &[operand, value] : {std::pair(binary.left.get(), left), std::pair(binary.right.get(), right)}) {
        if (ownsTemporary(*operand)) {
          emitFree(value, Type::String, operand->span);
        }
      }
      return result;
    }
    case ExpressionKind::Logical:
      return emitLogical(static_cast<const LogicalExpression &>(expression));
    case ExpressionKind::Conditional:
      return emitConditional(static_cast<const ConditionalExpression &>(expression));
    case ExpressionKind::Assign:
      return emitAssign(static_cast<const AssignExpression &>(expression));
    case ExpressionKind::Update:
      return emitUpdate(static_cast<const UpdateExpression &>(expression));
    case ExpressionKind::Call:
      return placePromise(emitCall(static_cast<const CallExpression &>(expression)), expression);
    case ExpressionKind::Cast: {
      const auto &cast = static_cast<const CastExpression &>(expression);
      if (cast.isAssertion) {
        return emitAssertion(cast);
      }
      if (cast.type.kind == TypeKind::Slice && ownsArray(*cast.operand)) {
        llvm::Value *array = emitExpression(*cast.operand);
        viewedArrays[cast.operand.get()] = array;
        return emitConversion(array, cast.operand->type, cast.type, cast.span);
      }
      return emitConversion(emitExpression(*cast.operand), cast.operand->type, cast.type, cast.span);
    }
    case ExpressionKind::Object:
      return emitObject(static_cast<const ObjectExpression &>(expression));
    case ExpressionKind::Function:
      return emitFunctionValue(*static_cast<const FunctionExpression &>(expression).function, expression.span);
    case ExpressionKind::Comma:
      emitExpression(*static_cast<const CommaExpression &>(expression).left);
      return emitExpression(*static_cast<const CommaExpression &>(expression).right);
    case ExpressionKind::Member: {
      const auto &member = static_cast<const MemberExpression &>(expression);
      if (member.object->type.kind == TypeKind::Object) {
        Place place = emitPlace(member);
        llvm::Value *value = readPlace(place);
        if (isUnnamedBuiltIn(*member.object) && holdsNothing(expression.type)) {
          emitFree(place.object, member.object->type, member.object->span);
        }
        return value;
      }
      if (isMixed(member.object->type)) {
        return emitUnionProperty(member);
      }
      if (member.object->type.isStep) {
        unsigned position = 0;
        if (member.property == "value") {
          position = 1;
        }
        return builder.CreateExtractValue(emitExpression(*member.object), position);
      }
      llvm::Value *object = emitExpression(*member.object);
      llvm::Value *length = emitElements(object, member.object->type, member.span).length;
      if (member.object->type == Type::String && !program.isLibrary(member.span.file)) {
        length = textUnits(object);
      }
      if (ownsArray(*member.object)) {
        freeList(object, *member.object, ownsElements(*member.object));
      } else if (ownsTemporary(*member.object)) {
        emitFree(object, Type::String, member.span);
      }
      return emitNatural(length, member.type);
    }
    case ExpressionKind::Index:
      return emitIndex(static_cast<const IndexExpression &>(expression));
    case ExpressionKind::Array:
      return emitArray(static_cast<const ArrayExpression &>(expression));
    case ExpressionKind::New:
      return emitNew(static_cast<const NewExpression &>(expression));
    case ExpressionKind::Template:
      return emitJoined(expression);
    case ExpressionKind::Null:
      return builder.getInt8(0);
    case ExpressionKind::TypeOf:
      return emitTypeOf(static_cast<const TypeOfExpression &>(expression));
    case ExpressionKind::InstanceOf:
    case ExpressionKind::In:
      return emitTest(static_cast<const TestExpression &>(expression));
    case ExpressionKind::NonNull:
      return emitNonNull(static_cast<const NonNullExpression &>(expression));
    case ExpressionKind::Chain:
      return emitChain(static_cast<const ChainExpression &>(expression));
    case ExpressionKind::Number:
    case ExpressionKind::Yield:
      return emitYield(static_cast<const YieldExpression &>(expression));
    case ExpressionKind::Await:
      return emitAwait(static_cast<const AwaitExpression &>(expression));
    case ExpressionKind::Spread:
    case ExpressionKind::As:
      break;
    }
    throw std::runtime_error("internal compiler error: unexpected expression");
  }

  llvm::Value *emitString(const std::string &text) {
    llvm::Constant *data = builder.CreateGlobalString(text);
    int64_t excess = 0;
    for (char character : text) {
      auto byte = static_cast<unsigned char>(character);
      excess += static_cast<int64_t>((byte & 0xC0) == 0x80) - static_cast<int64_t>(byte >= 0xF0);
    }
    uint64_t packed = text.size() | static_cast<uint64_t>(std::max<int64_t>(excess, 0)) << 32;
    return llvm::ConstantStruct::get(stringType, {data, builder.getInt64(packed)});
  }

  llvm::Value *emitUnary(const UnaryExpression &unary) {
    if (unary.operation == UnaryOperator::Not) {
      return builder.CreateNot(emitCondition(*unary.operand));
    }
    llvm::Value *value = emitExpression(*unary.operand);
    if (unary.operation == UnaryOperator::Plus) {
      return value;
    }
    if (unary.operation == UnaryOperator::BitNot) {
      if (isInteger(unary.type)) {
        return builder.CreateNot(value);
      }
      return builder.CreateSIToFP(builder.CreateNot(emitToInt32(value)), builder.getDoubleTy());
    }
    if (isInteger(unary.type)) {
      llvm::Value *zero = llvm::Constant::getNullValue(value->getType());
      return emitBinary(BinaryOperator::Subtract, unary.type, zero, value, unary.span);
    }
    return builder.CreateFNeg(value);
  }

  llvm::Value *emitToInt32(llvm::Value *value) {
#ifndef __EMSCRIPTEN__
    if (options.target.system == System::MacOS && options.target.isArm) {
      return builder.CreateIntrinsic(llvm::Intrinsic::aarch64_fjcvtzs, {value});
    }
#endif
    llvm::Value *size = builder.CreateUnaryIntrinsic(llvm::Intrinsic::fabs, value);
    llvm::Value *isSmall = builder.CreateFCmpOLT(size, llvm::ConstantFP::get(builder.getDoubleTy(), 0x1p63));
    llvm::BasicBlock *smallBlock = createBlock("small");
    llvm::BasicBlock *largeBlock = createBlock("large");
    llvm::BasicBlock *doneBlock = createBlock("converted");
    builder.CreateCondBr(isSmall, smallBlock, largeBlock, llvm::MDBuilder(context).createLikelyBranchWeights());
    builder.SetInsertPoint(smallBlock);
    llvm::Value *small = builder.CreateTrunc(builder.CreateFPToSI(value, builder.getInt64Ty()), builder.getInt32Ty());
    builder.CreateBr(doneBlock);
    builder.SetInsertPoint(largeBlock);
    llvm::Value *large = callRuntime("mero_to_int32", builder.getInt32Ty(), {value});
    builder.CreateBr(doneBlock);
    builder.SetInsertPoint(doneBlock);
    llvm::PHINode *result = builder.CreatePHI(builder.getInt32Ty(), 2);
    result->addIncoming(small, smallBlock);
    result->addIncoming(large, largeBlock);
    return result;
  }

  llvm::Value *emitBinary(BinaryOperator operation, Type type, llvm::Value *left, llvm::Value *right, Span span) {
    if (operation >= BinaryOperator::Equal) {
      return emitComparison(operation, type, left, right, span);
    }
    if (isInteger(type)) {
      return emitIntegerBinary(operation, type, left, right, span);
    }
    return emitFloatBinary(operation, left, right);
  }

  llvm::Value *emitTextEqual(llvm::Value *left, llvm::Value *right) {
    llvm::Value *length = textBytes(right);
    llvm::Value *otherLength = textBytes(left);
    llvm::Value *sameLength = builder.CreateICmpEQ(otherLength, length);
    if (!llvm::isa<llvm::ConstantInt>(length)) {
      length = otherLength;
    }
    llvm::BasicBlock *startBlock = builder.GetInsertBlock();
    llvm::BasicBlock *compareBlock = createBlock("compare");
    llvm::BasicBlock *endBlock = createBlock("endcompare");
    builder.CreateCondBr(sameLength, compareBlock, endBlock);
    builder.SetInsertPoint(compareBlock);
    llvm::Value *size = builder.CreateIntCast(length, builder.getIntPtrTy(module.getDataLayout()), false);
    llvm::Value *difference =
        callRuntime("memcmp", builder.getInt32Ty(),
                    {builder.CreateExtractValue(left, 0), builder.CreateExtractValue(right, 0), size});
    llvm::Value *isSame = builder.CreateICmpEQ(difference, builder.getInt32(0));
    jumpTo(endBlock);
    llvm::PHINode *result = builder.CreatePHI(builder.getInt1Ty(), 2);
    result->addIncoming(builder.getFalse(), startBlock);
    result->addIncoming(isSame, compareBlock);
    return result;
  }

  llvm::Value *emitTextComparison(BinaryOperator operation, llvm::Value *left, llvm::Value *right, Span span) {
    emitLiveCheck(builder.CreateExtractValue(left, 0), span);
    emitLiveCheck(builder.CreateExtractValue(right, 0), span);
    if (operation == BinaryOperator::Equal) {
      return emitTextEqual(left, right);
    }
    if (operation == BinaryOperator::NotEqual) {
      return builder.CreateNot(emitTextEqual(left, right));
    }
    llvm::Value *order = callRuntime("mero_string_compare", builder.getInt32Ty(),
                                     {builder.CreateExtractValue(left, 0), textBytes(left),
                                      builder.CreateExtractValue(right, 0), textBytes(right)});
    return emitComparison(operation, Type::Number32, order, builder.getInt32(0), span);
  }

  llvm::Value *emitComparison(BinaryOperator operation, Type type, llvm::Value *left, llvm::Value *right,
                              Span span) {
    type = underlying(type);
    if (type == Type::String) {
      return emitTextComparison(operation, left, right, span);
    }
    if (type.kind == TypeKind::Object && isDynamic(type)) {
      left = builder.CreateExtractValue(left, 0);
      right = builder.CreateExtractValue(right, 0);
    }

    bool isFloat = type == Type::Number || type == Type::Float32;
    bool isSignedInteger = isSigned(type);
    auto choose = [&](llvm::CmpInst::Predicate floating, llvm::CmpInst::Predicate signedInteger,
                      llvm::CmpInst::Predicate unsignedInteger) {
      if (isFloat) {
        return floating;
      }
      if (isSignedInteger) {
        return signedInteger;
      }
      return unsignedInteger;
    };

    llvm::CmpInst::Predicate predicate;
    switch (operation) {
    case BinaryOperator::Equal:
      predicate = choose(llvm::CmpInst::FCMP_OEQ, llvm::CmpInst::ICMP_EQ, llvm::CmpInst::ICMP_EQ);
      break;
    case BinaryOperator::NotEqual:
      predicate = choose(llvm::CmpInst::FCMP_UNE, llvm::CmpInst::ICMP_NE, llvm::CmpInst::ICMP_NE);
      break;
    case BinaryOperator::Less:
      predicate = choose(llvm::CmpInst::FCMP_OLT, llvm::CmpInst::ICMP_SLT, llvm::CmpInst::ICMP_ULT);
      break;
    case BinaryOperator::LessEqual:
      predicate = choose(llvm::CmpInst::FCMP_OLE, llvm::CmpInst::ICMP_SLE, llvm::CmpInst::ICMP_ULE);
      break;
    case BinaryOperator::Greater:
      predicate = choose(llvm::CmpInst::FCMP_OGT, llvm::CmpInst::ICMP_SGT, llvm::CmpInst::ICMP_UGT);
      break;
    case BinaryOperator::GreaterEqual:
      predicate = choose(llvm::CmpInst::FCMP_OGE, llvm::CmpInst::ICMP_SGE, llvm::CmpInst::ICMP_UGE);
      break;
    default:
      throw std::runtime_error("internal compiler error: unexpected comparison");
    }
    return builder.CreateCmp(predicate, left, right);
  }

  llvm::Value *emitOverflowing(llvm::Intrinsic::ID checked, llvm::Instruction::BinaryOps wrapping,
                               llvm::Value *left, llvm::Value *right, Span span) {
    if (!isDebug()) {
      return builder.CreateBinOp(wrapping, left, right);
    }
    llvm::Value *result = builder.CreateBinaryIntrinsic(checked, left, right);
    emitCheck(builder.CreateNot(builder.CreateExtractValue(result, 1)), "integer overflow", span);
    return builder.CreateExtractValue(result, 0);
  }

  llvm::Value *emitIntegerBinary(BinaryOperator operation, Type type, llvm::Value *left, llvm::Value *right,
                                 Span span) {
    bool isSignedInteger = isSigned(type);
    auto choose = [&](llvm::Intrinsic::ID whenSigned, llvm::Intrinsic::ID whenUnsigned) {
      if (isSignedInteger) {
        return whenSigned;
      }
      return whenUnsigned;
    };
    switch (operation) {
    case BinaryOperator::Add:
      return emitOverflowing(choose(llvm::Intrinsic::sadd_with_overflow, llvm::Intrinsic::uadd_with_overflow),
                             llvm::Instruction::Add, left, right, span);
    case BinaryOperator::Subtract:
      return emitOverflowing(choose(llvm::Intrinsic::ssub_with_overflow, llvm::Intrinsic::usub_with_overflow),
                             llvm::Instruction::Sub, left, right, span);
    case BinaryOperator::Multiply:
      return emitOverflowing(choose(llvm::Intrinsic::smul_with_overflow, llvm::Intrinsic::umul_with_overflow),
                             llvm::Instruction::Mul, left, right, span);
    case BinaryOperator::Divide:
    case BinaryOperator::Remainder:
      return emitIntegerDivision(operation == BinaryOperator::Divide, type, left, right, span);
    case BinaryOperator::BitAnd:
      return builder.CreateAnd(left, right);
    case BinaryOperator::BitOr:
      return builder.CreateOr(left, right);
    case BinaryOperator::BitXor:
      return builder.CreateXor(left, right);
    case BinaryOperator::ShiftLeft:
      return builder.CreateShl(left, maskShift(right));
    case BinaryOperator::ShiftRight:
      if (isSignedInteger) {
        return builder.CreateAShr(left, maskShift(right));
      }
      return builder.CreateLShr(left, maskShift(right));
    case BinaryOperator::ShiftRightUnsigned:
      return builder.CreateLShr(left, maskShift(right));
    default:
      throw std::runtime_error("internal compiler error: unexpected integer operator");
    }
  }

  llvm::Value *maskShift(llvm::Value *amount) {
    unsigned width = amount->getType()->getIntegerBitWidth();
    return builder.CreateAnd(amount, llvm::ConstantInt::get(amount->getType(), width - 1));
  }

  llvm::Value *emitIntegerDivision(bool isDivision, Type type, llvm::Value *left, llvm::Value *right, Span span) {
    llvm::Type *lowered = left->getType();
    emitCheck(builder.CreateICmpNE(right, llvm::Constant::getNullValue(lowered)), "division by zero", span);
    if (!isSigned(type)) {
      if (isDivision) {
        return builder.CreateUDiv(left, right);
      }
      return builder.CreateURem(left, right);
    }
    llvm::Value *isMinusOne = builder.CreateICmpEQ(right, llvm::Constant::getAllOnesValue(lowered));
    llvm::Value *divisor = builder.CreateSelect(isMinusOne, llvm::ConstantInt::get(lowered, 1), right);
    if (!isDivision) {
      return builder.CreateSRem(left, divisor);
    }
    if (isDebug()) {
      llvm::Value *minimum =
          llvm::ConstantInt::get(lowered, llvm::APInt::getSignedMinValue(lowered->getIntegerBitWidth()));
      llvm::Value *overflows = builder.CreateAnd(isMinusOne, builder.CreateICmpEQ(left, minimum));
      emitCheck(builder.CreateNot(overflows), "integer overflow", span);
    }
    return builder.CreateSelect(isMinusOne, builder.CreateNeg(left), builder.CreateSDiv(left, divisor));
  }

  llvm::Value *emitFloatBinary(BinaryOperator operation, llvm::Value *left, llvm::Value *right) {
    switch (operation) {
    case BinaryOperator::Add:
      return builder.CreateFAdd(left, right);
    case BinaryOperator::Subtract:
      return builder.CreateFSub(left, right);
    case BinaryOperator::Multiply:
      return builder.CreateFMul(left, right);
    case BinaryOperator::Divide:
      return builder.CreateFDiv(left, right);
    case BinaryOperator::Remainder:
      return builder.CreateFRem(left, right);
    case BinaryOperator::Power: {
      llvm::Type *original = left->getType();
      llvm::Type *wide = builder.getDoubleTy();
      llvm::FunctionCallee power = runtimeFunction("mero_power", wide, {wide, wide});
      llvm::Value *result =
          builder.CreateCall(power, {builder.CreateFPCast(left, wide), builder.CreateFPCast(right, wide)});
      return builder.CreateFPCast(result, original);
    }
    default:
      break;
    }

    llvm::Value *leftBits = emitToInt32(left);
    llvm::Value *rightBits = emitToInt32(right);
    llvm::Value *result = nullptr;
    switch (operation) {
    case BinaryOperator::BitAnd:
      result = builder.CreateAnd(leftBits, rightBits);
      break;
    case BinaryOperator::BitOr:
      result = builder.CreateOr(leftBits, rightBits);
      break;
    case BinaryOperator::BitXor:
      result = builder.CreateXor(leftBits, rightBits);
      break;
    case BinaryOperator::ShiftLeft:
      result = builder.CreateShl(leftBits, maskShift(rightBits));
      break;
    case BinaryOperator::ShiftRight:
      result = builder.CreateAShr(leftBits, maskShift(rightBits));
      break;
    case BinaryOperator::ShiftRightUnsigned:
      return builder.CreateUIToFP(builder.CreateLShr(leftBits, maskShift(rightBits)), builder.getDoubleTy());
    default:
      throw std::runtime_error("internal compiler error: unexpected number operator");
    }
    return builder.CreateSIToFP(result, builder.getDoubleTy());
  }

  llvm::Value *emitLogical(const LogicalExpression &logical) {
    if (logical.operation == LogicalOperator::Coalesce || logical.left->type != logical.type) {
      return emitMixedLogical(logical);
    }
    llvm::Value *left = emitExpression(*logical.left);
    llvm::Value *condition = emitTruthiness(left, logical.left->type);
    llvm::BasicBlock *leftBlock = builder.GetInsertBlock();
    llvm::BasicBlock *rightBlock = createBlock("right");
    llvm::BasicBlock *endBlock = createBlock("endlogical");
    if (logical.operation == LogicalOperator::And) {
      builder.CreateCondBr(condition, rightBlock, endBlock);
    } else {
      builder.CreateCondBr(condition, endBlock, rightBlock);
    }
    builder.SetInsertPoint(rightBlock);
    llvm::Value *right = emitExpression(*logical.right);
    rightBlock = builder.GetInsertBlock();
    jumpTo(endBlock);
    llvm::PHINode *result = builder.CreatePHI(valueType(logical.type), 2);
    result->addIncoming(left, leftBlock);
    result->addIncoming(right, rightBlock);
    return result;
  }

  llvm::Value *emitConditional(const ConditionalExpression &conditional) {
    llvm::BasicBlock *trueBlock = createBlock("whentrue");
    llvm::BasicBlock *falseBlock = createBlock("whenfalse");
    llvm::BasicBlock *endBlock = createBlock("endconditional");
    builder.CreateCondBr(emitCondition(*conditional.condition), trueBlock, falseBlock);
    builder.SetInsertPoint(trueBlock);
    llvm::Value *whenTrue = emitExpression(*conditional.whenTrue);
    trueBlock = builder.GetInsertBlock();
    builder.CreateBr(endBlock);
    builder.SetInsertPoint(falseBlock);
    llvm::Value *whenFalse = emitExpression(*conditional.whenFalse);
    falseBlock = builder.GetInsertBlock();
    jumpTo(endBlock);
    if (conditional.type == Type::Void) {
      return nullptr;
    }
    llvm::PHINode *result = builder.CreatePHI(valueType(conditional.type), 2);
    result->addIncoming(whenTrue, trueBlock);
    result->addIncoming(whenFalse, falseBlock);
    return result;
  }

  llvm::Value *emitAssign(const AssignExpression &assign) {
    if (assign.logical) {
      return emitLogicalAssign(assign);
    }
    Place place = emitPlace(*assign.target);
    Type type = assign.narrowed.value_or(place.type);
    llvm::Value *result = nullptr;
    if (!assign.operation) {
      result = emitExpression(*assign.value);
    } else {
      llvm::Value *current = emitConversion(readPlace(place), place.type, type, assign.span);
      if (type == Type::String) {
        std::vector<Part> parts = {{current, Type::String, false, assign.target->span}};
        emitLiveCheck(builder.CreateExtractValue(current, 0), assign.target->span);
        collectParts(*assign.value, parts);
        result = emitJoin(parts, assign.span);
      } else {
        llvm::Value *operand = emitExpression(*assign.value);
        result = emitBinary(*assign.operation, type, current, operand, assign.span);
      }
    }
    writePlace(place, emitConversion(result, type, place.type, assign.span));
    return result;
  }

  llvm::Value *emitUpdate(const UpdateExpression &update) {
    Place place = emitPlace(*update.target);
    Type type = update.narrowed.value_or(place.type);
    llvm::Value *current = emitConversion(readPlace(place), place.type, type, update.span);
    llvm::Value *one = emitConstant(constantFromDouble(1), type);
    BinaryOperator operation = BinaryOperator::Subtract;
    if (update.isIncrement) {
      operation = BinaryOperator::Add;
    }
    llvm::Value *result = emitBinary(operation, type, current, one, update.span);
    writePlace(place, emitConversion(result, type, place.type, update.span));
    if (update.isPrefix) {
      return result;
    }
    return current;
  }

  bool hasFamilyDispose(const ClassStatement &declaration) const {
    const Member *dispose = findMember(*declaration.shape, "dispose");
    if (dispose != nullptr && dispose->kind == MemberKind::Method) {
      return true;
    }
    for (const ClassStatement *derived : declaration.derived) {
      if (hasFamilyDispose(*derived)) {
        return true;
      }
    }
    return false;
  }

  static const FunctionStatement *disposerOf(const Shape &shape) {
    const Member *dispose = findMember(shape, "dispose");
    if (shape.declaration == nullptr || dispose == nullptr || dispose->kind != MemberKind::Method) {
      return nullptr;
    }
    return dispose->method;
  }

  void collectFields(const ClassStatement &declaration, std::vector<const Member *> &fields) {
    if (declaration.base != nullptr) {
      collectFields(*declaration.base, fields);
    }
    std::vector<const Member *> own;
    for (const Member &member : declaration.shape->members) {
      if (member.owner == &declaration && member.kind == MemberKind::Field) {
        own.push_back(&member);
      }
    }
    sortFields(own);
    fields.insert(fields.end(), own.begin(), own.end());
  }

  void sortFields(std::vector<const Member *> &fields) {
    std::sort(fields.begin(), fields.end(), [&](const Member *left, const Member *right) {
      auto leftAlignment = module.getDataLayout().getABITypeAlign(lowerType(left->type));
      auto rightAlignment = module.getDataLayout().getABITypeAlign(lowerType(right->type));
      if (leftAlignment != rightAlignment) {
        return rightAlignment < leftAlignment;
      }
      return left->name < right->name;
    });
  }

  const Layout &layoutOf(const Shape *shape) {
    shape = shape->canonical;
    auto known = layouts.find(shape);
    if (known != layouts.end()) {
      return known->second;
    }
    Layout layout;
    std::vector<llvm::Type *> types;
    std::vector<const Member *> fields;
    if (shape->declaration != nullptr) {
      layout.hasTable = shape->declaration->isPolymorphic();
      if (layout.hasTable) {
        types.push_back(builder.getPtrTy());
      }
      collectFields(*shape->declaration, fields);
    } else {
      for (const Member &member : shape->members) {
        fields.push_back(&member);
      }
      if (shape->isForeign) {
        std::sort(fields.begin(), fields.end(),
                  [](const Member *left, const Member *right) { return left->position < right->position; });
      } else {
        sortFields(fields);
      }
    }
    for (const Member *field : fields) {
      layout.fields[field->name] = static_cast<unsigned>(types.size());
      types.push_back(lowerType(field->type));
    }
    layout.type = llvm::StructType::get(context, types);
    return layouts[shape] = std::move(layout);
  }

  uint64_t objectSize(Type type) {
    return module.getDataLayout().getTypeAllocSize(layoutOf(type.shape).type).getFixedValue();
  }

  llvm::Value *fieldAddress(llvm::Value *object, Type type, const std::string &name) {
    const Layout &layout = layoutOf(type.shape);
    return builder.CreateStructGEP(layout.type, object, layout.fields.at(name));
  }

  static size_t memberIndex(const Shape &shape, const std::string &name) {
    return static_cast<size_t>(findMember(shape, name) - shape.members.data());
  }

  llvm::Value *loadTableSlot(llvm::Value *table, size_t slot, llvm::Type *type) {
    llvm::Value *address = builder.CreateConstInBoundsGEP1_64(builder.getInt64Ty(), table, slot);
    llvm::LoadInst *load = builder.CreateLoad(type, address);
    load->setMetadata(llvm::LLVMContext::MD_invariant_load, llvm::MDNode::get(context, {}));
    return load;
  }

  llvm::Value *memberAddress(llvm::Value *object, Type type, const std::string &name, Span span) {
    if (!isDynamic(type)) {
      emitLiveCheck(object, span);
      return fieldAddress(object, type, name);
    }
    llvm::Value *data = builder.CreateExtractValue(object, 0);
    llvm::Value *table = builder.CreateExtractValue(object, 1);
    emitLiveCheck(data, span);
    size_t slot = memberIndex(*type.shape->canonical, name) + 1;
    return builder.CreateInBoundsGEP(builder.getInt8Ty(), data, loadTableSlot(table, slot, builder.getInt64Ty()));
  }

  llvm::Value *allocateObject(Type type, Span span) {
    if (isGeneral(type)) {
      return callRuntimeAt("mero_create_promise", builder.getPtrTy(), {builder.getInt64(objectSize(type))}, span);
    }
    if (isError(type)) {
      return callRuntimeAt("mero_create_error", builder.getPtrTy(), {builder.getInt64(objectSize(type))}, span);
    }
    std::vector<llvm::Type *> types = {builder.getInt64Ty(), builder.getInt32Ty(), builder.getInt32Ty()};
    llvm::FunctionCallee callee = runtimeFunction("mero_create_object", builder.getPtrTy(), types);
    auto *function = llvm::cast<llvm::Function>(callee.getCallee());
    if (!function->hasFnAttribute("alloc-family")) {
      function->addFnAttr("alloc-family", "mero");
      function->addFnAttr(llvm::Attribute::getWithAllocKind(context, llvm::AllocFnKind::Alloc |
                                                                         llvm::AllocFnKind::Uninitialized));
      function->addFnAttr(llvm::Attribute::getWithAllocSizeArgs(context, 0, std::nullopt));
      function->addRetAttr(llvm::Attribute::NoAlias);
      function->addRetAttr(llvm::Attribute::NonNull);
      function->addRetAttr(llvm::Attribute::getWithAlignment(context, llvm::Align(8)));
    }
    return builder.CreateCall(callee, {builder.getInt64(objectSize(type)),
                                       lineOf(span),
                                       builder.getInt32(static_cast<uint32_t>(span.column))});
  }

  void releaseObject(llvm::Value *object, Type type, Span span) {
    if (isGeneral(type)) {
      callRuntimeAt("mero_free_promise", builder.getVoidTy(), {object}, span);
      return;
    }
    if (isError(type)) {
      callRuntimeAt("mero_free_error", builder.getVoidTy(), {object}, span);
      return;
    }
    std::vector<llvm::Type *> types = {builder.getPtrTy(), builder.getInt32Ty(), builder.getInt32Ty()};
    llvm::FunctionCallee callee = runtimeFunction("mero_free_object", builder.getVoidTy(), types);
    auto *function = llvm::cast<llvm::Function>(callee.getCallee());
    if (!function->hasFnAttribute("alloc-family")) {
      function->addFnAttr("alloc-family", "mero");
      function->addFnAttr(llvm::Attribute::get(context, llvm::Attribute::AllocKind,
                                               static_cast<uint64_t>(llvm::AllocFnKind::Free)));
      function->addParamAttr(0, llvm::Attribute::AllocatedPointer);
    }
    builder.CreateCall(callee, {object, lineOf(span),
                                builder.getInt32(static_cast<uint32_t>(span.column))});
  }

  void emitDisposeSlot(llvm::Value *object, llvm::Value *table) {
    llvm::Value *disposer = loadTableSlot(table, 0, builder.getPtrTy());
    llvm::BasicBlock *disposeBlock = createBlock("dispose");
    llvm::BasicBlock *endBlock = createBlock("enddispose");
    builder.CreateCondBr(builder.CreateIsNotNull(disposer), disposeBlock, endBlock);
    builder.SetInsertPoint(disposeBlock);
    builder.CreateCall(llvm::FunctionType::get(builder.getVoidTy(), {builder.getPtrTy()}, false), disposer, {object});
    jumpTo(endBlock);
  }

  void emitFreeObject(llvm::Value *value, Type type, Span span) {
    llvm::Value *object = value;
    if (isDynamic(type)) {
      object = builder.CreateExtractValue(value, 0);
    }
    if (isDebug()) {
      callRuntimeAt("mero_check_owned", builder.getVoidTy(), {object}, span);
    }
    if (isDynamic(type)) {
      emitDisposeSlot(object, builder.CreateExtractValue(value, 1));
    } else if (type.shape->declaration != nullptr && type.shape->declaration->isPolymorphic()) {
      if (hasFamilyDispose(*type.shape->declaration)) {
        emitDisposeSlot(object, loadClassTable(object));
      }
    } else if (const FunctionStatement *disposer = disposerOf(*type.shape)) {
      llvm::Value *previous = enterLibrary(*disposer, span);
      builder.CreateCall(functions.at(disposer), {object});
      leaveLibrary(previous);
    }
    if (isError(type)) {
      llvm::Value *message = emitLoad(fieldAddress(object, type, "message"), Type::String, fieldTag);
      callRuntimeAt("mero_free_error_text", builder.getVoidTy(),
                    {builder.CreateExtractValue(message, 0), textBytes(message)}, span);
    }
    releaseObject(object, type, span);
  }

  llvm::Value *loadClassTable(llvm::Value *object) {
    llvm::LoadInst *load = builder.CreateLoad(builder.getPtrTy(), object);
    load->setMetadata(llvm::LLVMContext::MD_tbaa, fieldTag);
    return load;
  }

  bool hasNarrowPointers() const {
    return module.getDataLayout().getPointerSize() < 8;
  }

  llvm::StructType *tableType(const std::vector<llvm::Type *> &slots) {
    std::vector<llvm::Type *> fields;
    for (llvm::Type *slot : slots) {
      fields.push_back(slot);
      if (slot->isPointerTy() && hasNarrowPointers()) {
        fields.push_back(builder.getInt32Ty());
      }
    }
    return llvm::StructType::get(context, fields);
  }

  std::vector<llvm::Constant *> padSlots(const std::vector<llvm::Constant *> &slots) {
    std::vector<llvm::Constant *> fields;
    for (llvm::Constant *slot : slots) {
      fields.push_back(slot);
      if (slot->getType()->isPointerTy() && hasNarrowPointers()) {
        fields.push_back(builder.getInt32(0));
      }
    }
    return fields;
  }

  llvm::GlobalVariable *createTable(const std::vector<llvm::Constant *> &slots, const std::string &name) {
    std::vector<llvm::Type *> types;
    for (llvm::Constant *slot : slots) {
      types.push_back(slot->getType());
    }
    llvm::Constant *value = llvm::ConstantStruct::get(tableType(types), padSlots(slots));
    auto *table = new llvm::GlobalVariable(module, value->getType(), true, llvm::GlobalValue::InternalLinkage, value,
                                           name);
    table->setAlignment(llvm::Align(8));
    return table;
  }

  llvm::GlobalVariable *classTable(const ClassStatement &declaration) {
    auto known = classTables.find(&declaration);
    if (known != classTables.end()) {
      return known->second;
    }
    llvm::Constant *nothing = llvm::ConstantPointerNull::get(builder.getPtrTy());
    std::vector<llvm::Constant *> slots = {nothing};
    if (const FunctionStatement *disposer = disposerOf(*declaration.shape)) {
      slots[0] = functions.at(disposer);
    }
    for (const FunctionStatement *method : declaration.virtuals) {
      if (method->isAbstract) {
        slots.push_back(nothing);
      } else {
        slots.push_back(functions.at(method));
      }
    }
    return classTables[&declaration] = createTable(slots, "mero.table." + declaration.name);
  }

  template <typename Emit>
  llvm::Function *createThunk(llvm::FunctionType *type, const std::string &name, Emit emit, bool throws = false) {
    llvm::Function *thunk = createFunction(type, name);
    llvm::IRBuilderBase::InsertPointGuard guard(builder);
    llvm::Function *outer = std::exchange(currentFunction, thunk);
    std::vector<std::vector<Cleanup>> outerScopes = std::exchange(scopes, {{}});
    std::vector<Handler> outerHandlers = std::exchange(handlers, {});
    bool outerThrows = std::exchange(currentThrows, throws);
    std::optional<GeneratorState> outerGenerator = std::exchange(generator, std::nullopt);
    llvm::Value *outerFrame = std::exchange(currentFrame, nullptr);
    builder.SetInsertPoint(createBlock("entry"));
    DebugPause pause(*this);
    std::vector<llvm::Value *> arguments;
    for (llvm::Argument &argument : thunk->args()) {
      arguments.push_back(&argument);
    }
    emitSuccess(emit(arguments));
    currentFrame = outerFrame;
    currentThrows = outerThrows;
    generator = outerGenerator;
    handlers = std::move(outerHandlers);
    scopes = std::move(outerScopes);
    currentFunction = outer;
    return thunk;
  }

  llvm::Function *createResumer() {
    llvm::FunctionType *type = llvm::FunctionType::get(builder.getVoidTy(), {builder.getPtrTy()}, false);
    return createThunk(type, "mero.resume", [&](std::vector<llvm::Value *> arguments) -> llvm::Value * {
      builder.CreateIntrinsic(llvm::Intrinsic::coro_resume, {}, {arguments[0]});
      return nullptr;
    });
  }

  llvm::Function *createReporter() {
    llvm::FunctionType *type = llvm::FunctionType::get(builder.getVoidTy(), {builder.getPtrTy()}, false);
    return createThunk(type, "mero.report", [&](std::vector<llvm::Value *> arguments) -> llvm::Value * {
      emitUncaught(arguments[0]);
      startUnreachableBlock();
      return nullptr;
    });
  }

  static bool isVirtual(const FunctionStatement &method) {
    return method.isAbstract || !method.overriders.empty();
  }

  llvm::Value *emitRawMethod(const FunctionStatement &method, llvm::Value *object,
                             const std::vector<llvm::Value *> &arguments, bool allowsVirtual) {
    llvm::Value *previous = enterLibrary(method, callSpan);
    if (!allowsVirtual || !isVirtual(method)) {
      llvm::Value *returned = builder.CreateCall(functions.at(&method), arguments);
      leaveLibrary(previous);
      return splitResult(returned, method.throws);
    }
    llvm::FunctionType *type =
        lowerSignature(parameterTypes(method), *method.returnType, true, method.takesCount, method.throws);
    llvm::Value *code = loadTableSlot(loadClassTable(object), method.slot + 1, builder.getPtrTy());
    llvm::Value *returned = builder.CreateCall(type, code, arguments);
    leaveLibrary(previous);
    return splitResult(returned, method.throws);
  }

  llvm::Value *emitMethod(const FunctionStatement &method, llvm::Value *object, std::vector<llvm::Value *> arguments,
                          size_t provided, bool allowsVirtual = true) {
    llvm::Value *result = nullptr;
    arguments.insert(arguments.begin(), object);
    if (method.returnType->kind == TypeKind::FixedArray) {
      result = createTemporary(lowerType(*method.returnType), "result");
      arguments.insert(arguments.begin(), result);
    }
    if (method.takesCount) {
      arguments.push_back(builder.getInt32(static_cast<uint32_t>(provided)));
    }
    llvm::Value *value = emitRawMethod(method, object, arguments, allowsVirtual);
    if (result != nullptr) {
      return result;
    }
    return value;
  }

  llvm::Function *memberThunk(const Shape &source, const Member &member, Type wanted) {
    auto key = std::make_pair(static_cast<const Shape *>(&source), member.name + " " + typeName(wanted));
    auto known = memberThunks.find(key);
    if (known != memberThunks.end()) {
      return known->second;
    }
    std::string name = "mero.thunk." + member.name;
    llvm::Function *thunk = nullptr;
    if (member.method != nullptr) {
      const FunctionStatement &method = *member.method;
      Type result = wanted.signature->result;
      llvm::FunctionType *type =
          lowerSignature(wanted.signature->parameters, result, true, false, program.valuesThrow);
      size_t receiver = firstParameter(method) - 1;
      size_t given = wanted.signature->parameters.size();
      thunk = createThunk(type, name, [&](std::vector<llvm::Value *> arguments) {
        for (size_t index = given; index < method.parameters.size(); index++) {
          arguments.push_back(llvm::Constant::getNullValue(valueType(method.parameters[index].type)));
        }
        if (method.takesCount) {
          arguments.push_back(builder.getInt32(static_cast<uint32_t>(given)));
        }
        llvm::Value *value = emitRawMethod(method, arguments[receiver], arguments, true);
        if (*method.returnType == result) {
          return value;
        }
        return emitConversion(value, *method.returnType, result, method.span);
      }, program.valuesThrow);
    } else {
      const Signature &signature = *member.type.signature;
      llvm::FunctionType *type =
          lowerSignature(signature.parameters, signature.result, true, false, program.valuesThrow);
      size_t receiver = 0;
      if (signature.result.kind == TypeKind::FixedArray) {
        receiver = 1;
      }
      thunk = createThunk(type, name, [&](std::vector<llvm::Value *> arguments) -> llvm::Value * {
        Type owner = objectOf(source.canonical);
        llvm::Value *closure = emitLoad(fieldAddress(arguments[receiver], owner, member.name), member.type, fieldTag);
        arguments[receiver] = builder.CreateExtractValue(closure, 1);
        checkClosure(arguments[receiver], Span());
        return splitResult(builder.CreateCall(type, builder.CreateExtractValue(closure, 0), arguments),
                           program.valuesThrow);
      }, program.valuesThrow);
    }
    memberThunks[key] = thunk;
    return thunk;
  }

  llvm::GlobalVariable *interfaceTable(const Shape *target, const Shape *source) {
    target = target->canonical;
    source = source->canonical;
    auto known = interfaceTables.find({target, source});
    if (known != interfaceTables.end()) {
      return known->second;
    }
    std::vector<llvm::Type *> types = {builder.getPtrTy()};
    for (const Member &member : target->members) {
      if (member.kind == MemberKind::Method) {
        types.push_back(builder.getPtrTy());
      } else {
        types.push_back(builder.getInt64Ty());
      }
    }
    types.insert(types.end(), target->upcasts.size(), builder.getPtrTy());
    llvm::StructType *type = tableType(types);
    auto *table = new llvm::GlobalVariable(module, type, true, llvm::GlobalValue::InternalLinkage, nullptr,
                                           "mero.interface");
    table->setAlignment(llvm::Align(8));
    interfaceTables[{target, source}] = table;

    std::vector<llvm::Constant *> slots = {llvm::ConstantPointerNull::get(builder.getPtrTy())};
    if (source->declaration != nullptr && source->declaration->isPolymorphic()) {
      if (hasFamilyDispose(*source->declaration)) {
        slots[0] = familyDisposer();
      }
    } else if (const FunctionStatement *disposer = disposerOf(*source)) {
      slots[0] = functions.at(disposer);
    }
    const Layout &layout = layoutOf(source);
    const llvm::StructLayout *offsets = module.getDataLayout().getStructLayout(layout.type);
    for (const Member &member : target->members) {
      if (member.kind == MemberKind::Method) {
        slots.push_back(memberThunk(*source, *findMember(*source, member.name), member.type));
      } else {
        slots.push_back(builder.getInt64(offsets->getElementOffset(layout.fields.at(member.name)).getFixedValue()));
      }
    }
    for (const Shape *upcast : target->upcasts) {
      slots.push_back(interfaceTable(upcast, source));
    }
    table->setInitializer(llvm::ConstantStruct::get(type, padSlots(slots)));
    return table;
  }

  llvm::Function *familyDisposer() {
    if (llvm::Function *known = module.getFunction("mero.dispose")) {
      return known;
    }
    auto *type = llvm::FunctionType::get(builder.getVoidTy(), {builder.getPtrTy()}, false);
    return createThunk(type, "mero.dispose", [&](std::vector<llvm::Value *> arguments) -> llvm::Value * {
      emitDisposeSlot(arguments[0], loadClassTable(arguments[0]));
      return nullptr;
    });
  }

  llvm::Value *attachTable(llvm::Value *object, llvm::Value *table) {
    llvm::Value *pair = builder.CreateInsertValue(llvm::PoisonValue::get(pairType), object, 0);
    return builder.CreateInsertValue(pair, table, 1);
  }

  llvm::Value *convertObject(llvm::Value *value, Type source, Type target) {
    if (target.shape->declaration != nullptr) {
      return value;
    }
    if (!isDynamic(source)) {
      return attachTable(value, interfaceTable(target.shape, source.shape));
    }
    const Shape &shape = *source.shape->canonical;
    size_t position = 0;
    while (shape.upcasts[position] != target.shape->canonical) {
      position++;
    }
    size_t slot = 1 + shape.members.size() + position;
    return attachTable(builder.CreateExtractValue(value, 0),
                       loadTableSlot(builder.CreateExtractValue(value, 1), slot, builder.getPtrTy()));
  }

  llvm::Value *emitObject(const ObjectExpression &object) {
    std::vector<llvm::Value *> values;
    for (const ObjectEntry &entry : object.entries) {
      values.push_back(emitExpression(*entry.value));
    }
    const Shape &shape = *object.type.shape;
    std::vector<llvm::Value *> fields;
    for (const Member &member : shape.members) {
      fields.push_back(emitEntry(object, values, member));
    }
    llvm::Value *result = allocateObject(object.type, object.span);
    for (size_t index = 0; index < fields.size(); index++) {
      const Member &member = shape.members[index];
      emitStore(fields[index], fieldAddress(result, object.type, member.name), member.type, fieldTag);
    }
    for (size_t index = 0; index < values.size(); index++) {
      const Expression &source = *object.entries[index].value;
      if (object.entries[index].isSpread && source.kind == ExpressionKind::Object) {
        emitFree(values[index], source.type, source.span);
      }
    }
    if (isDynamic(object.type)) {
      return attachTable(result, interfaceTable(&shape, &shape));
    }
    return result;
  }

  llvm::Value *emitEntry(const ObjectExpression &object, const std::vector<llvm::Value *> &values,
                         const Member &member) {
    for (size_t index = object.entries.size(); index > 0; index--) {
      const ObjectEntry &entry = object.entries[index - 1];
      if (!entry.isSpread) {
        if (entry.name == member.name) {
          return values[index - 1];
        }
        continue;
      }
      Type type = entry.value->type;
      const Member *found = findMember(*type.shape, member.name);
      bool isGiven = found != nullptr && found->access == Access::Public && !entry.excluded.contains(member.name) &&
                     (found->kind == MemberKind::Field || type.shape->declaration == nullptr);
      if (isGiven) {
        llvm::Value *address = memberAddress(values[index - 1], type, member.name, entry.span);
        return emitConversion(emitLoad(address, found->type, fieldTag), found->type, member.type, entry.span);
      }
    }
    if (member.isOptional) {
      return emitConversion(builder.getInt8(0), Type::Undefined, member.type, object.span);
    }
    throw std::runtime_error("internal compiler error: missing property");
  }

  void emitConstruct(const ClassStatement &declaration, llvm::Value *object, const std::vector<llvm::Value *> &arguments,
                     size_t provided) {
    if (declaration.constructor) {
      emitMethod(*declaration.constructor, object, arguments, provided, false);
      return;
    }
    if (declaration.base != nullptr) {
      emitConstruct(*declaration.base, object, arguments, provided);
    }
    llvm::Value *previous = enterLibrary(*declaration.initializer, callSpan);
    llvm::Value *returned = builder.CreateCall(functions.at(declaration.initializer.get()), {object});
    leaveLibrary(previous);
    splitResult(returned, declaration.initializer->throws);
  }

  void holdBorrowed(const FunctionStatement &constructor, const std::vector<ExpressionPointer> &arguments,
                    size_t provided, const std::vector<llvm::Value *> &values, Finishers &finishers) {
    for (size_t index = 0; index < provided; index++) {
      if (constructor.parameters[index].isBorrowed && ownsTemporary(*arguments[index])) {
        addFinisher(finishers, [this, value = values[index], span = arguments[index]->span]() {
          emitFree(value, Type::String, span);
        });
      }
    }
  }

  llvm::Value *emitNewObject(const NewExpression &expression) {
    const ClassStatement &declaration = *expression.type.shape->declaration;
    Finishers finishers;
    std::vector<llvm::Value *> arguments = emitArguments(expression.arguments, finishers);
    if (const FunctionStatement *constructor = constructorOf(&declaration)) {
      holdBorrowed(*constructor, expression.arguments, expression.provided, arguments, finishers);
      bool isBuiltIn = declaration.span.file == program.prelude;
      for (size_t index = 0; isBuiltIn && index < expression.provided; index++) {
        const Expression &argument = *expression.arguments[index];
        const Expression *plain = &argument;
        while (plain->kind == ExpressionKind::Cast) {
          plain = static_cast<const CastExpression &>(*plain).operand.get();
        }
        if (ownsArray(*plain)) {
          addFinisher(finishers, [this, value = arguments[index], &argument]() {
            emitFree(value, argument.type, argument.span);
          });
        }
      }
      freeBorrowedArguments(*constructor, expression.arguments, arguments, finishers);
      arguments = padArguments(*constructor, arguments);
    }
    llvm::Value *object = allocateObject(expression.type, expression.span);
    builder.CreateMemSet(object, builder.getInt8(0), objectSize(expression.type), llvm::Align(8));
    if (declaration.isPolymorphic()) {
      builder.CreateStore(classTable(declaration), object)->setMetadata(llvm::LLVMContext::MD_tbaa, fieldTag);
    }
    size_t mark = hold([this, object, &expression]() { releaseObject(object, expression.type, expression.span); });
    callSpan = expression.span;
    emitConstruct(declaration, object, arguments, expression.provided);
    dropHolds(mark);
    if (isError(expression.type)) {
      llvm::Value *line = lineOf(expression.span);
      llvm::Value *column = builder.getInt32(static_cast<uint32_t>(expression.span.column));
      if (program.isLibrary(expression.span.file)) {
        line = callRuntime("mero_error_line", builder.getInt32Ty(), {line});
        column = callRuntime("mero_error_column", builder.getInt32Ty(), {column});
      }
      emitStore(line, fieldAddress(object, expression.type, "%line"), Type::Number32, fieldTag);
      emitStore(column, fieldAddress(object, expression.type, "%column"), Type::Number32, fieldTag);
    }
    finish(finishers);
    return object;
  }

  llvm::StructType *environmentType(const FunctionStatement &function) {
    llvm::Type *pointer = builder.getPtrTy();
    std::vector<llvm::Type *> types = {pointer, pointer, pointer, builder.getInt64Ty()};
    for (const Variable *variable : function.captures) {
      if (variable->isMutated) {
        types.push_back(pointer);
      } else {
        types.push_back(lowerType(variable->type));
      }
    }
    return llvm::StructType::get(context, types);
  }

  void openEnvironment(const FunctionStatement &function) {
    llvm::StructType *type = environmentType(function);
    for (size_t index = 0; index < function.captures.size(); index++) {
      const Variable *variable = function.captures[index];
      unsigned field = static_cast<unsigned>(index) + closureHeaderFields;
      llvm::Value *address = builder.CreateStructGEP(type, currentEnvironment, field);
      if (variable->isMutated && !variable->isBoxed) {
        address = builder.CreateLoad(builder.getPtrTy(), address);
      }
      slots[variable] = {address, variable->isBoxed};
    }
  }

  llvm::Value *emitEnvironment(const FunctionStatement &function, bool isCallback, Span span) {
    if (function.captures.empty()) {
      return llvm::ConstantPointerNull::get(builder.getPtrTy());
    }
    if (isCallback && currentSource == &function && !function.isAsync) {
      return currentEnvironment;
    }
    llvm::StructType *type = environmentType(function);
    uint64_t size = module.getDataLayout().getTypeAllocSize(type).getFixedValue();
    uint64_t boxes = 0;
    for (const Variable *variable : function.captures) {
      if (variable->isBoxed) {
        boxes++;
      }
    }
    llvm::Value *environment = nullptr;
    if (!isCallback) {
      environment = callRuntimeAt("mero_create_closure", builder.getPtrTy(),
                                  {builder.getInt64(size), builder.getInt64(boxes)}, span);
    } else if (isDebug()) {
      environment = callRuntimeAt("mero_create_callback", builder.getPtrTy(), {builder.getInt64(size)}, span);
    } else {
      environment = createTemporary(type, "environment");
    }
    for (size_t index = 0; index < function.captures.size(); index++) {
      const Variable *variable = function.captures[index];
      llvm::Value *address =
          builder.CreateStructGEP(type, environment, static_cast<unsigned>(index) + closureHeaderFields);
      if (variable->isBoxed) {
        llvm::Value *box = builder.CreateLoad(builder.getPtrTy(), slots.at(variable).address);
        if (!isCallback) {
          if (program.usesThreads) {
            callRuntime("mero_retain_box", builder.getVoidTy(), {box});
          } else {
            llvm::Value *count = builder.CreateLoad(builder.getInt64Ty(), box);
            builder.CreateStore(builder.CreateAdd(count, builder.getInt64(1)), box);
          }
        }
        builder.CreateStore(box, address);
      } else if (variable->isMutated) {
        builder.CreateStore(addressOf(variable), address);
      } else {
        emitStore(emitLoad(addressOf(variable), variable->type), address, variable->type);
      }
    }
    return environment;
  }

  void endCallback(const FunctionStatement &function, llvm::Value *environment, Span span) {
    if (isDebug() && !function.captures.empty() && environment != currentEnvironment) {
      callRuntimeAt("mero_end_callback", builder.getVoidTy(), {environment}, span);
    }
  }

  void checkClosure(llvm::Value *environment, Span span) {
    if (isDebug() && !llvm::isa<llvm::Constant>(environment)) {
      callRuntimeAt("mero_check_closure", builder.getVoidTy(), {environment}, span);
    }
  }

  llvm::Function *functionCode(const FunctionStatement &function) {
    size_t count = function.parameters.size();
    while (count > 0 && function.parameters[count - 1].type == Type::Undefined) {
      count--;
    }
    bool isWhole = count == function.parameters.size();
    if (function.kind == FunctionKind::Closure && !function.takesCount && function.throws == program.valuesThrow &&
        isWhole) {
      return functions.at(&function);
    }
    auto known = valueThunks.find(&function);
    if (known != valueThunks.end()) {
      return known->second;
    }
    std::vector<Type> wanted = parameterTypes(function);
    wanted.resize(count);
    llvm::FunctionType *type =
        lowerSignature(wanted, *function.returnType, true, false, program.valuesThrow);
    size_t receiver = 0;
    if (function.returnType->kind == TypeKind::FixedArray) {
      receiver = 1;
    }
    llvm::Function *thunk =
        createThunk(type, symbolName(function) + ".value", [&](std::vector<llvm::Value *> arguments) {
          if (!takesReceiver(function)) {
            arguments.erase(arguments.begin() + static_cast<std::ptrdiff_t>(receiver));
          }
          for (size_t index = count; index < function.parameters.size(); index++) {
            arguments.push_back(builder.getInt8(0));
          }
          if (function.takesCount) {
            arguments.push_back(builder.getInt32(static_cast<uint32_t>(function.parameters.size())));
          }
          return splitResult(builder.CreateCall(functions.at(&function), arguments), function.throws);
        }, program.valuesThrow);
    valueThunks[&function] = thunk;
    return thunk;
  }

  llvm::Value *emitFunctionValue(const FunctionStatement &function, Span span) {
    return attachTable(functionCode(function), emitEnvironment(function, false, span));
  }

  void addFinisher(Finishers &finishers, std::function<void()> finisher) {
    hold(finisher);
    finishers.push_back(std::move(finisher));
  }

  void finish(const Finishers &finishers) {
    dropHolds(scopes.back().size() - finishers.size());
    for (const std::function<void()> &finisher : finishers) {
      finisher();
    }
  }

  static const FunctionStatement *callbackOf(const Expression &expression) {
    if (expression.kind == ExpressionKind::Function) {
      const auto &closure = static_cast<const FunctionExpression &>(expression);
      if (closure.isCallback) {
        return closure.function.get();
      }
    }
    if (expression.kind == ExpressionKind::Identifier) {
      const auto &identifier = static_cast<const IdentifierExpression &>(expression);
      if (identifier.isCallback) {
        return identifier.function;
      }
    }
    return nullptr;
  }

  llvm::Value *emitArgument(const Expression &argument, Finishers &finishers) {
    if (const FunctionStatement *function = callbackOf(argument)) {
      llvm::Value *environment = emitEnvironment(*function, true, argument.span);
      Span span = argument.span;
      addFinisher(finishers, [this, function, environment, span]() { endCallback(*function, environment, span); });
      return attachTable(functionCode(*function), environment);
    }
    llvm::Value *value = emitCopy(emitExpression(argument), argument.type);
    if (argument.kind == ExpressionKind::Array && static_cast<const ArrayExpression &>(argument).isTemporary) {
      Type type = argument.type;
      Span span = argument.span;
      addFinisher(finishers, [this, value, type, span]() { emitFree(value, type, span); });
    }
    return value;
  }

  std::vector<llvm::Value *> emitArguments(const std::vector<ExpressionPointer> &arguments, Finishers &finishers) {
    std::vector<llvm::Value *> values;
    for (const ExpressionPointer &argument : arguments) {
      values.push_back(emitArgument(*argument, finishers));
    }
    return values;
  }

  std::vector<llvm::Value *> padArguments(const FunctionStatement &function, std::vector<llvm::Value *> values) {
    size_t count = function.parameters.size();
    if (values.size() == count) {
      return values;
    }
    bool hasRest = function.parameters.back().isRest;
    llvm::Value *rest = nullptr;
    if (hasRest) {
      rest = values.back();
      values.pop_back();
      count--;
    }
    while (values.size() < count) {
      values.push_back(llvm::Constant::getNullValue(valueType(function.parameters[values.size()].type)));
    }
    if (hasRest) {
      values.push_back(rest);
    }
    return values;
  }

  const FunctionStatement *constructorOf(const ClassStatement *declaration) const {
    while (declaration != nullptr && !declaration->constructor) {
      declaration = declaration->base;
    }
    if (declaration == nullptr) {
      return nullptr;
    }
    return declaration->constructor.get();
  }

  Callable emitCallable(const Expression &expression) {
    Callable callable;
    callable.span = expression.span;
    callable.signature = *expression.type.signature;
    if (const FunctionStatement *function = callbackOf(expression)) {
      callable.function = function;
      callable.environment = emitEnvironment(*function, true, expression.span);
      return callable;
    }
    llvm::Value *value = emitExpression(expression);
    callable.environment = builder.CreateExtractValue(value, 1);
    checkClosure(callable.environment, expression.span);
    if (expression.kind == ExpressionKind::Identifier) {
      const Variable *variable = static_cast<const IdentifierExpression &>(expression).variable;
      if (variable != nullptr && variable->function != nullptr) {
        callable.function = variable->function;
        return callable;
      }
    }
    callable.code = builder.CreateExtractValue(value, 0);
    return callable;
  }

  void endCallable(const Expression &expression, const Callable &callable) {
    if (const FunctionStatement *function = callbackOf(expression)) {
      endCallback(*function, callable.environment, expression.span);
    }
  }

  llvm::Value *invoke(const Callable &callable, std::vector<llvm::Value *> arguments) {
    llvm::Value *result = nullptr;
    size_t count = arguments.size();
    bool hasEnvironment = callable.function == nullptr || takesReceiver(*callable.function);
    if (hasEnvironment) {
      arguments.insert(arguments.begin(), callable.environment);
    }
    if (callable.signature.result.kind == TypeKind::FixedArray) {
      result = createTemporary(lowerType(callable.signature.result), "result");
      arguments.insert(arguments.begin(), result);
    }
    llvm::Value *value = nullptr;
    if (callable.function == nullptr) {
      llvm::FunctionType *type = lowerSignature(callable.signature.parameters, callable.signature.result, true, false,
                                                program.valuesThrow);
      value = splitResult(builder.CreateCall(type, callable.code, arguments), program.valuesThrow);
    } else {
      for (size_t index = count; index < callable.function->parameters.size(); index++) {
        arguments.push_back(llvm::Constant::getNullValue(valueType(callable.function->parameters[index].type)));
      }
      if (callable.function->takesCount) {
        arguments.push_back(builder.getInt32(static_cast<uint32_t>(count)));
      }
      value = splitResult(builder.CreateCall(functions.at(callable.function), arguments), callable.function->throws);
    }
    if (result != nullptr) {
      return result;
    }
    return value;
  }

  llvm::Value *emitPointerMethod(const CallExpression &call) {
    llvm::Value *pointer = emitExpression(*call.arguments[0]);
    if (call.builtin == Builtin::PointerCopy) {
      llvm::Value *copy = callRuntimeAt(
          "mero_create_text", builder.getPtrTy(),
          {builder.CreateExtractValue(pointer, 0), textBytes(pointer)}, call.span);
      if (ownsTemporary(*call.arguments[0])) {
        emitFree(pointer, Type::String, call.span);
      }
      return copy;
    }
    if (call.builtin == Builtin::PointerCast) {
      return pointer;
    }
    llvm::Value *count = builder.getInt64(static_cast<uint64_t>(-1));
    if (call.arguments.size() > 1) {
      count = emitPosition(*call.arguments[1], "a position");
    }
    if (call.builtin == Builtin::PointerOffset) {
      return builder.CreateGEP(lowerType(*call.type.element), pointer, count);
    }
    if (call.builtin == Builtin::PointerView) {
      return createPair(pointer, count);
    }
    return packText(callRuntimeAt("mero_text_at", stringType, {pointer, count}, call.span));
  }

#ifndef __EMSCRIPTEN__
  static std::optional<llvm::Attribute::AttrKind> extensionOf(Type type) {
    type = underlying(type);
    if (type.kind == TypeKind::Union || type == Type::Void || type == Type::Float32) {
      return std::nullopt;
    }
    int width = bitWidth(type);
    if (width == 0 || width > 32) {
      return std::nullopt;
    }
    if (isSigned(type)) {
      return llvm::Attribute::SExt;
    }
    return llvm::Attribute::ZExt;
  }

  template <typename Target>
  void addExtensions(Target *target, const std::vector<Type> &parameters, Type result) {
    for (unsigned index = 0; index < parameters.size(); index++) {
      if (std::optional<llvm::Attribute::AttrKind> kind = extensionOf(parameters[index])) {
        target->addParamAttr(index, *kind);
      }
    }
    if (std::optional<llvm::Attribute::AttrKind> kind = extensionOf(result)) {
      target->addRetAttr(*kind);
    }
  }

  llvm::Type *foreignType(Type type) {
    if (withoutNullish(type).kind == TypeKind::Function) {
      return builder.getPtrTy();
    }
    return lowerType(type);
  }

  llvm::Function *foreignFunction(const FunctionStatement &function) {
    std::vector<Type> parameters = parameterTypes(function);
    std::vector<llvm::Type *> types;
    for (Type parameter : parameters) {
      types.push_back(foreignType(parameter));
    }
    llvm::FunctionType *type = llvm::FunctionType::get(lowerType(*function.returnType), types, function.isVariadic);
    if (llvm::Function *known = module.getFunction(function.name)) {
      if (known->getFunctionType() != type) {
        throw CompileError(function.span, "'" + function.name + "' is declared twice with different types");
      }
      return known;
    }
    auto *declared = llvm::Function::Create(type, llvm::GlobalValue::ExternalLinkage, function.name, module);
    addExtensions(declared, parameters, *function.returnType);
    return declared;
  }

  llvm::Function *foreignCallback(const FunctionStatement &function, Type type, Span span) {
    if (!function.captures.empty() || !function.usedClosures.empty()) {
      throw CompileError(span, "a function given to C cannot use outside variables");
    }
    const Signature &signature = *type.signature;
    std::vector<llvm::Type *> types;
    for (Type parameter : signature.parameters) {
      types.push_back(lowerType(parameter));
    }
    auto *thunk = llvm::Function::Create(llvm::FunctionType::get(lowerType(signature.result), types, false),
                                         llvm::GlobalValue::InternalLinkage, "mero.callback." + function.name, module);
    addExtensions(thunk, signature.parameters, signature.result);
    emitThunk(thunk, function, nullptr);
    return thunk;
  }

  void emitForeignExports(llvm::Function *initializer) {
    for (const auto &[name, function] : program.foreignExports) {
      if (module.getFunction(name) != nullptr) {
        throw CompileError(function->span, "'" + name + "' is already the name of a C function used here");
      }
      std::vector<Type> parameters = parameterTypes(*function);
      std::vector<llvm::Type *> types;
      for (Type parameter : parameters) {
        types.push_back(lowerType(parameter));
      }
      auto *exported = llvm::Function::Create(llvm::FunctionType::get(lowerType(*function->returnType), types, false),
                                              llvm::GlobalValue::ExternalLinkage, name, module);
      addExtensions(exported, parameters, *function->returnType);
      emitThunk(exported, *function, initializer);
    }
  }

  void emitThunk(llvm::Function *thunk, const FunctionStatement &function, llvm::Function *initializer) {
    llvm::Function *outerFunction = std::exchange(currentFunction, thunk);
    llvm::IRBuilder<>::InsertPoint outerPoint = builder.saveIP();
    builder.SetInsertPoint(llvm::BasicBlock::Create(context, "entry", thunk));
    if (initializer != nullptr) {
      callRuntime("mero_open_library", builder.getVoidTy(), {initializer});
    }
    std::vector<llvm::Value *> arguments;
    if (takesReceiver(function)) {
      arguments.push_back(llvm::ConstantPointerNull::get(builder.getPtrTy()));
    }
    for (size_t index = 0; index < function.parameters.size(); index++) {
      arguments.push_back(thunk->getArg(static_cast<unsigned>(index)));
    }
    if (function.takesCount) {
      arguments.push_back(builder.getInt32(static_cast<uint32_t>(function.parameters.size())));
    }
    llvm::Value *value = builder.CreateCall(functions.at(&function), arguments);
    if (function.throws) {
      llvm::Value *error = value;
      if (!value->getType()->isPointerTy()) {
        error = builder.CreateExtractValue(value, 1);
        value = builder.CreateExtractValue(value, 0);
      }
      llvm::BasicBlock *failBlock = createBlock("fail");
      llvm::BasicBlock *doneBlock = createBlock("done");
      builder.CreateCondBr(builder.CreateIsNull(error), doneBlock, failBlock);
      builder.SetInsertPoint(failBlock);
      emitUncaught(error);
      builder.SetInsertPoint(doneBlock);
    }
    if (thunk->getReturnType()->isVoidTy()) {
      builder.CreateRetVoid();
    } else {
      builder.CreateRet(value);
    }
    currentFunction = outerFunction;
    builder.restoreIP(outerPoint);
  }

  llvm::Value *emitForeignArgument(const Expression &argument, Type target, Finishers &finishers) {
    Type plain = withoutNullish(target);
    if (isNullish(argument.type)) {
      emitExpression(argument);
      return llvm::ConstantPointerNull::get(builder.getPtrTy());
    }
    if (plain.kind == TypeKind::Function) {
      const FunctionStatement *function = nullptr;
      if (argument.kind == ExpressionKind::Function) {
        function = static_cast<const FunctionExpression &>(argument).function.get();
      } else {
        function = static_cast<const IdentifierExpression &>(argument).function;
      }
      return foreignCallback(*function, plain, argument.span);
    }
    llvm::Value *value = emitExpression(argument);
    if (ownsTemporary(argument) || ownsArray(argument)) {
      addFinisher(finishers, [this, value, &argument]() { emitFree(value, argument.type, argument.span); });
    }
    if (argument.type == Type::String) {
      llvm::Value *text = callRuntimeAt(
          "mero_open_text", builder.getPtrTy(),
          {builder.CreateExtractValue(value, 0), textBytes(value)}, argument.span);
      addFinisher(finishers, [this, text]() { callRuntime("mero_close_text", builder.getVoidTy(), {text}); });
      return text;
    }
    if (isSequence(argument.type)) {
      return emitElements(value, argument.type, argument.span).data;
    }
    return value;
  }

  llvm::Value *emitForeignCall(const CallExpression &call) {
    const FunctionStatement &function = *call.function;
    llvm::Function *callee = foreignFunction(function);
    std::vector<llvm::Value *> arguments;
    std::vector<Type> types = parameterTypes(function);
    Finishers finishers;
    for (size_t index = 0; index < call.arguments.size(); index++) {
      const Expression &argument = *call.arguments[index];
      bool isExtra = index >= types.size();
      Type target = argument.type;
      if (!isExtra) {
        target = types[index];
      }
      llvm::Value *value = emitForeignArgument(argument, target, finishers);
      Type base = underlying(argument.type);
      if (isExtra && base == Type::Float32) {
        value = builder.CreateFPExt(value, builder.getDoubleTy());
      } else if (isExtra && value->getType()->isIntegerTy() && value->getType()->getIntegerBitWidth() < 32) {
        value = builder.CreateIntCast(value, builder.getInt32Ty(), isSigned(base));
      }
      arguments.push_back(value);
    }
    llvm::CallInst *result = builder.CreateCall(callee, arguments);
    addExtensions(result, types, *function.returnType);
    finish(finishers);
    return result;
  }
#endif

  llvm::Value *emitFunctionCall(const CallExpression &call) {
    const FunctionStatement &function = *call.function;
#ifndef __EMSCRIPTEN__
    if (function.isForeign) {
      return emitForeignCall(call);
    }
#endif
    std::vector<llvm::Value *> arguments;
    llvm::Value *result = nullptr;
    llvm::Value *environment = nullptr;
    bool isVariable = false;
    if (call.type.kind == TypeKind::FixedArray) {
      result = createTemporary(lowerType(call.type), "result");
    }
    if (function.kind == FunctionKind::Closure) {
      const Expression &callee = *call.callee;
      isVariable = callee.kind == ExpressionKind::Identifier &&
                   static_cast<const IdentifierExpression &>(callee).variable != nullptr;
      if (isVariable) {
        environment = builder.CreateExtractValue(emitExpression(callee), 1);
        checkClosure(environment, call.span);
      } else {
        environment = emitEnvironment(function, true, call.span);
      }
    }
    bool isDelayed = std::exchange(delayedCall, nullptr) == &call && (environment == nullptr || isVariable);
    size_t mark = scopes.back().size();
    if (environment != nullptr && !isVariable) {
      hold([this, &function, environment, &call]() { endCallback(function, environment, call.span); });
    }
    Finishers finishers;
    std::vector<llvm::Value *> values = emitArguments(call.arguments, finishers);
    freeBorrowedArguments(function, call.arguments, values, finishers);
    values = padArguments(function, values);
    if (result != nullptr) {
      arguments.push_back(result);
    }
    if (environment != nullptr) {
      arguments.push_back(environment);
    }
    arguments.insert(arguments.end(), values.begin(), values.end());
    if (function.takesCount) {
      arguments.push_back(builder.getInt32(static_cast<uint32_t>(call.provided)));
    }
    llvm::Value *previous = enterLibrary(function, call.span);
    llvm::Value *returned = builder.CreateCall(functions.at(&function), arguments);
    leaveLibrary(previous);
    llvm::Value *value = splitResult(returned, function.throws);
    if (function.returnsView && isTextView(call) && ownsTemporary(*call.arguments[0])) {
      value = keepText(value, call.span);
      emitFree(values[0], Type::String, call.span);
    }
    if (isDelayed) {
      delayedFinishers = std::move(finishers);
      return value;
    }
    finish(finishers);
    dropHolds(mark);
    if (environment != nullptr && !isVariable) {
      endCallback(function, environment, call.span);
    }
    if (result != nullptr) {
      return result;
    }
    return value;
  }

  const Expression *libraryReceiver(const Expression &receiver) const {
    const Expression *root = &receiver;
    while (root->kind == ExpressionKind::Member && static_cast<const MemberExpression &>(*root).getter != nullptr) {
      root = static_cast<const MemberExpression &>(*root).object.get();
    }
    if (root->kind != ExpressionKind::Call) {
      return nullptr;
    }
    const auto &call = static_cast<const CallExpression &>(*root);
    if (call.callKind != CallKind::Function || !program.isLibrary(call.function->span.file)) {
      return nullptr;
    }
    return root;
  }

  bool isUnnamedBuiltIn(const Expression &expression) const {
    if (expression.kind != ExpressionKind::New || expression.type.kind != TypeKind::Object ||
        static_cast<const NewExpression &>(expression).isCached || expression.type.shape->declaration == nullptr) {
      return false;
    }
    static const std::set<std::string> files = {"<mero:url>", "<mero:date>", "<mero:regexp>", "<mero:http>"};
    size_t file = expression.type.shape->declaration->span.file;
    return file == program.prelude || files.contains(options.sources[file].path);
  }

  static bool holdsNothing(Type type) {
    if (type.kind == TypeKind::Union) {
      const std::vector<Type> &members = type.alternatives->members;
      return std::all_of(members.begin(), members.end(), holdsNothing);
    }
    return type == Type::Void || type == Type::Boolean || isNullish(type) || isNumeric(type);
  }

  static bool endsReceiver(const CallExpression &call) {
    bool isApart = call.type == Type::String || (call.type.kind == TypeKind::Array && holdsNothing(*call.type.element));
    return holdsNothing(call.type) || (isApart && call.isFresh && !call.function->returnsView);
  }

  llvm::Value *emitObjectCall(const CallExpression &call) {
    bool isDelayed = std::exchange(delayedCall, nullptr) == &call;
    Finishers receiverFinishers;
    Finishers finishers;
    llvm::Value *result = nullptr;
    if (call.callKind == CallKind::Value) {
      Callable callable;
      callable.signature = *call.callee->type.signature;
      llvm::Value *value = emitExpression(*call.callee);
      callable.code = builder.CreateExtractValue(value, 0);
      callable.environment = builder.CreateExtractValue(value, 1);
      std::vector<llvm::Value *> arguments = emitArguments(call.arguments, finishers);
      checkClosure(callable.environment, call.span);
      result = invoke(callable, arguments);
    } else if (call.callKind == CallKind::SuperConstructor) {
      const ClassStatement &base = *currentSource->owner->base;
      std::vector<llvm::Value *> arguments = emitArguments(call.arguments, finishers);
      if (const FunctionStatement *constructor = constructorOf(&base)) {
        holdBorrowed(*constructor, call.arguments, call.provided, arguments, finishers);
        arguments = padArguments(*constructor, arguments);
      }
      llvm::Value *object = emitLoad(addressOf(currentSource->thisVariable), objectOf(currentSource->owner->shape));
      emitConstruct(base, object, arguments, call.provided);
    } else {
      const auto &member = static_cast<const MemberExpression &>(*call.callee);
      const Expression *outerDelay = std::exchange(delayedCall, libraryReceiver(*member.object));
      Finishers outerFinishers = std::exchange(delayedFinishers, {});
      llvm::Value *object = emitExpression(*member.object);
      delayedCall = outerDelay;
      receiverFinishers = std::exchange(delayedFinishers, std::move(outerFinishers));
      if (isUnnamedBuiltIn(*member.object) && endsReceiver(call)) {
        addFinisher(receiverFinishers, [this, object, &member]() {
          emitFree(object, member.object->type, member.object->span);
        });
      }
      std::vector<llvm::Value *> arguments = emitArguments(call.arguments, finishers);
      if (call.callKind == CallKind::Interface) {
        result = emitInterfaceCall(call, member, object, arguments);
      } else {
        emitLiveCheck(object, call.span);
        freeBorrowedArguments(*call.function, call.arguments, arguments, finishers);
        callSpan = call.span;
        result = emitMethod(*call.function, object, padArguments(*call.function, arguments), call.provided,
                            call.callKind == CallKind::Method);
      }
    }
    if (isDelayed) {
      finishers.insert(finishers.begin(), receiverFinishers.begin(), receiverFinishers.end());
      delayedFinishers = std::move(finishers);
      return result;
    }
    finish(finishers);
    finish(receiverFinishers);
    return result;
  }

  llvm::Value *emitInterfaceCall(const CallExpression &call, const MemberExpression &member, llvm::Value *object,
                                 const std::vector<llvm::Value *> &arguments) {
    Type type = member.object->type;
    const Member &found = *findMember(*type.shape->canonical, member.property);
    Callable callable;
    callable.signature = *found.type.signature;
    if (isDynamic(type)) {
      callable.environment = builder.CreateExtractValue(object, 0);
      emitLiveCheck(callable.environment, call.span);
      size_t slot = memberIndex(*type.shape->canonical, member.property) + 1;
      callable.code = loadTableSlot(builder.CreateExtractValue(object, 1), slot, builder.getPtrTy());
      return invoke(callable, arguments);
    }
    llvm::Value *address = memberAddress(object, type, member.property, call.span);
    llvm::Value *closure = emitLoad(address, found.type, fieldTag);
    callable.code = builder.CreateExtractValue(closure, 0);
    callable.environment = builder.CreateExtractValue(closure, 1);
    checkClosure(callable.environment, call.span);
    return invoke(callable, arguments);
  }

  llvm::Value *emitSpreadArray(const ArrayExpression &array) {
    Type element = *array.type.element;
    llvm::Type *lowered = lowerType(element);
    std::vector<llvm::Value *> values;
    std::vector<Elements> parts;
    llvm::Value *total = builder.getInt64(0);
    size_t mark = scopes.back().size();
    for (const ExpressionPointer &value : array.elements) {
      if (value->kind != ExpressionKind::Spread) {
        values.push_back(emitExpression(*value));
        continue;
      }
      const Expression &operand = *static_cast<const SpreadExpression &>(*value).operand;
      values.push_back(emitExpression(operand));
      if (ownsArray(operand)) {
        holdValue(values.back(), operand.type, operand.span);
      }
    }
    dropHolds(mark);
    for (size_t index = 0; index < values.size(); index++) {
      Elements elements = {values[index], builder.getInt64(1)};
      if (array.elements[index]->kind == ExpressionKind::Spread) {
        const Expression &operand = *static_cast<const SpreadExpression &>(*array.elements[index]).operand;
        elements = emitElements(values[index], operand.type, operand.span);
      }
      parts.push_back(elements);
      total = builder.CreateNUWAdd(total, elements.length);
    }
    emitCheck(builder.CreateICmpULE(total, builder.getInt64(static_cast<uint64_t>(maximumLength))),
              "this array is too long", array.span);
    llvm::Value *result =
        callArrayRuntime("mero_create_array", {total, builder.getInt64(sizeOf(element))}, array.span);
    llvm::Value *data = loadHeader(result, DataField);
    llvm::Value *position = builder.getInt64(0);
    for (size_t index = 0; index < parts.size(); index++) {
      llvm::Value *address = builder.CreateInBoundsGEP(lowered, data, position);
      if (array.elements[index]->kind == ExpressionKind::Spread) {
        const Expression &operand = *static_cast<const SpreadExpression &>(*array.elements[index]).operand;
        llvm::MaybeAlign alignment = module.getDataLayout().getABITypeAlign(lowered);
        builder.CreateMemCpy(address, alignment, parts[index].data, alignment,
                             builder.CreateMul(parts[index].length, builder.getInt64(sizeOf(element))));
        if (ownsArray(operand)) {
          emitFree(values[index], operand.type, operand.span);
        }
      } else {
        emitStore(values[index], address, element, elementTag);
      }
      position = builder.CreateNUWAdd(position, parts[index].length);
    }
    return result;
  }

  void appendElement(llvm::Value *array, llvm::Value *value, Type element, Span span) {
    llvm::Value *length = loadHeader(array, LengthField);
    llvm::BasicBlock *growBlock = createBlock("grow");
    llvm::BasicBlock *readyBlock = createBlock("ready");
    llvm::Value *isFull = builder.CreateICmpEQ(length, loadHeader(array, CapacityField));
    builder.CreateCondBr(isFull, growBlock, readyBlock, llvm::MDBuilder(context).createUnlikelyBranchWeights());
    builder.SetInsertPoint(growBlock);
    callRuntimeAt("mero_grow_array", builder.getVoidTy(), {array, builder.getInt64(sizeOf(element))}, span);
    jumpTo(readyBlock);
    llvm::Value *address = builder.CreateInBoundsGEP(lowerType(element), loadHeader(array, DataField), length);
    emitStore(value, address, element, elementTag);
    storeHeader(builder.CreateNUWAdd(length, builder.getInt64(1)), array, LengthField);
  }

  static bool freesRejected(const CallExpression &call) {
    if (call.builtin != Builtin::Filter || call.arguments[1]->kind != ExpressionKind::Function) {
      return false;
    }
    const FunctionStatement &function = *static_cast<const FunctionExpression &>(*call.arguments[1]).function;
    return function.isExpressionBody && *function.returnType == Type::Boolean && ownsElements(*call.arguments[0]);
  }

  llvm::Value *emitCallbackMethod(const CallExpression &call) {
    const Expression &receiver = *call.arguments[0];
    Type type = receiver.type;
    Type element = *type.element;
    llvm::Value *object = emitExpression(receiver);
    size_t mark = scopes.back().size();
    if (ownsArray(receiver)) {
      holdValue(object, type, call.span);
    }
    if (call.builtin == Builtin::Sort) {
      emitSort(call, object, type);
      dropHolds(mark);
      return object;
    }
    llvm::Type *wide = builder.getInt64Ty();
    Callable callback = emitCallable(*call.arguments[1]);
    hold([this, &call, callback]() { endCallable(*call.arguments[1], callback); });
    llvm::Value *state = nullptr;
    llvm::Value *created = nullptr;
    if (call.builtin == Builtin::Reduce) {
      state = createTemporary(lowerType(call.type), "accumulator");
      llvm::Value *start = emitExpression(*call.arguments[2]);
      if (call.isFresh) {
        start = keepText(start, call.span);
      }
      emitStore(start, state, call.type);
    } else if (call.builtin == Builtin::Some || call.builtin == Builtin::Every) {
      state = createTemporary(builder.getInt1Ty(), "answer");
      builder.CreateStore(builder.getInt1(call.builtin == Builtin::Every), state);
    } else if (call.builtin == Builtin::FindIndex) {
      state = createTemporary(wide, "found");
      builder.CreateStore(llvm::ConstantInt::getSigned(wide, -1), state);
    }
    llvm::Value *limit = emitElements(object, type, call.span).length;
    if (call.builtin == Builtin::Map || call.builtin == Builtin::Filter) {
      Type result = *call.type.element;
      llvm::Value *capacity = builder.getInt64(0);
      if (call.builtin == Builtin::Map) {
        capacity = limit;
      }
      created = callArrayRuntime("mero_create_array", {capacity, builder.getInt64(sizeOf(result))}, call.span);
      storeHeader(builder.getInt64(0), created, LengthField);
      holdValue(created, call.type, call.span);
    }
    llvm::Value *mapped = nullptr;
    if (call.builtin == Builtin::Map) {
      mapped = loadHeader(created, DataField);
    }
    llvm::Value *position = createTemporary(wide, "position");
    builder.CreateStore(builder.getInt64(0), position);
    llvm::BasicBlock *conditionBlock = createBlock("condition");
    llvm::BasicBlock *bodyBlock = createBlock("body");
    llvm::BasicBlock *updateBlock = createBlock("update");
    llvm::BasicBlock *endBlock = createBlock("endloop");
    jumpTo(conditionBlock);
    llvm::Value *index = builder.CreateLoad(wide, position);
    Elements elements = emitElements(object, type, call.span);
    builder.CreateCondBr(builder.CreateAnd(builder.CreateICmpULT(index, limit),
                                           builder.CreateICmpULT(index, elements.length)),
                         bodyBlock, endBlock);
    builder.SetInsertPoint(bodyBlock);
    llvm::Value *address = builder.CreateInBoundsGEP(lowerType(element), elements.data, index);
    llvm::Value *value = emitCopy(emitLoad(address, element, elementTag), element);
    std::vector<llvm::Value *> arguments;
    if (call.builtin == Builtin::Reduce) {
      arguments.push_back(emitCopy(emitLoad(state, call.type), call.type));
    }
    arguments.push_back(value);
    size_t indexPosition = arguments.size();
    size_t count = callback.signature.parameters.size();
    if (count > indexPosition) {
      arguments.push_back(emitNatural(index, callback.signature.parameters[indexPosition]));
      arguments.push_back(object);
    }
    arguments.resize(count);
    llvm::Value *result = invoke(callback, arguments);
    Type resultType = callback.signature.result;
    if (call.builtin == Builtin::Reduce) {
      if (call.isFresh) {
        emitFree(emitLoad(state, call.type), call.type, call.span);
      }
      emitStore(result, state, call.type);
      builder.CreateBr(updateBlock);
    } else if (call.builtin == Builtin::ForEach) {
      builder.CreateBr(updateBlock);
    } else if (call.builtin == Builtin::Map) {
      emitStore(result, builder.CreateInBoundsGEP(lowerType(resultType), mapped, index), resultType, elementTag);
      builder.CreateBr(updateBlock);
    } else {
      llvm::BasicBlock *matchBlock = createBlock("match");
      llvm::Value *isMatch = emitTruthiness(result, resultType);
      if (call.builtin == Builtin::Every) {
        isMatch = builder.CreateNot(isMatch);
      }
      llvm::BasicBlock *rejectBlock = updateBlock;
      if (freesRejected(call)) {
        rejectBlock = createBlock("reject");
      }
      builder.CreateCondBr(isMatch, matchBlock, rejectBlock);
      builder.SetInsertPoint(matchBlock);
      if (call.builtin == Builtin::Filter) {
        if (freesRejected(call)) {
          builder.SetInsertPoint(rejectBlock);
          emitFree(value, element, call.span);
          builder.CreateBr(updateBlock);
          builder.SetInsertPoint(matchBlock);
        }
        appendElement(created, value, element, call.span);
        builder.CreateBr(updateBlock);
      } else {
        if (call.builtin == Builtin::FindIndex) {
          builder.CreateStore(index, state);
        } else {
          builder.CreateStore(builder.getInt1(call.builtin == Builtin::Some), state);
        }
        builder.CreateBr(endBlock);
      }
    }
    builder.SetInsertPoint(updateBlock);
    builder.CreateStore(builder.CreateNUWAdd(index, builder.getInt64(1)), position);
    builder.CreateBr(conditionBlock);
    builder.SetInsertPoint(endBlock);
    dropHolds(mark);
    if (call.builtin == Builtin::Map) {
      storeHeader(builder.CreateLoad(wide, position), created, LengthField);
    }
    endCallable(*call.arguments[1], callback);
    if (ownsArray(receiver)) {
      emitFree(object, type, call.span);
    }
    if (created != nullptr) {
      return created;
    }
    if (call.builtin == Builtin::Reduce) {
      return emitLoad(state, call.type);
    }
    if (call.builtin == Builtin::FindIndex) {
      return emitNatural(builder.CreateLoad(wide, state), call.type);
    }
    if (state != nullptr) {
      return builder.CreateLoad(builder.getInt1Ty(), state);
    }
    return nullptr;
  }

  template <typename Condition, typename Body> void emitLoop(Condition condition, Body body) {
    llvm::BasicBlock *conditionBlock = createBlock("condition");
    llvm::BasicBlock *bodyBlock = createBlock("body");
    llvm::BasicBlock *endBlock = createBlock("endloop");
    jumpTo(conditionBlock);
    builder.CreateCondBr(condition(), bodyBlock, endBlock);
    builder.SetInsertPoint(bodyBlock);
    body();
    builder.CreateBr(conditionBlock);
    builder.SetInsertPoint(endBlock);
  }

  void emitSort(const CallExpression &call, llvm::Value *object, Type type) {
    Type element = *type.element;
    Callable comparison;
    if (call.arguments.size() > 1) {
      comparison = emitCallable(*call.arguments[1]);
    }
    Elements elements = emitElements(object, type, call.span);
    llvm::Type *pointer = builder.getPtrTy();
    llvm::Type *wide = builder.getInt64Ty();
    llvm::Value *size = builder.getInt64(sizeOf(element));
    llvm::Value *bytes = builder.CreateMul(elements.length, size);
    llvm::Value *buffer = callRuntimeAt("mero_create_buffer", pointer,
                                        {builder.CreateAdd(builder.CreateMul(bytes, builder.getInt64(2)),
                                                           builder.getInt64(1))},
                                        call.span);
    llvm::MaybeAlign alignment = module.getDataLayout().getABITypeAlign(lowerType(element));
    builder.CreateMemCpy(buffer, alignment, elements.data, alignment, bytes);
    llvm::Value *scratch = builder.CreateInBoundsGEP(builder.getInt8Ty(), buffer, bytes);
    llvm::Value *none = llvm::ConstantPointerNull::get(builder.getPtrTy());
    llvm::Value *code = none;
    llvm::Value *environment = none;
    if (comparison.code != nullptr) {
      code = comparison.code;
    }
    if (comparison.environment != nullptr) {
      environment = comparison.environment;
    }
    bool throws = call.arguments.size() > 1 && program.valuesThrow;
    if (comparison.function != nullptr) {
      throws = comparison.function->throws;
    }
    llvm::Type *sorterResult = pointer;
    if (throws) {
      sorterResult = throwingType(pointer);
    }
    auto *sorterType = llvm::FunctionType::get(sorterResult, {pointer, wide, pointer, pointer, pointer}, false);
    llvm::Function *sorter =
        createThunk(sorterType, "mero.sort", [&](const std::vector<llvm::Value *> &arguments) {
          Callable inner = comparison;
          inner.code = nullptr;
          if (comparison.code != nullptr) {
            inner.code = arguments[3];
          }
          inner.environment = arguments[4];
          return emitSorter(arguments[0], arguments[1], arguments[2], element, inner, call.arguments.size() > 1);
        }, throws);
    size_t mark = hold([this, &call, buffer, comparison]() {
      callRuntime("mero_free_buffer", builder.getVoidTy(), {buffer});
      if (call.arguments.size() > 1) {
        endCallable(*call.arguments[1], comparison);
      }
    });
    llvm::Value *sorted = splitResult(
        builder.CreateCall(sorter, {buffer, elements.length, scratch, code, environment}), throws);
    dropHolds(mark);
    Elements latest = emitElements(object, type, call.span);
    llvm::Value *count = builder.CreateBinaryIntrinsic(llvm::Intrinsic::umin, elements.length, latest.length);
    builder.CreateMemCpy(latest.data, alignment, sorted, alignment, builder.CreateMul(count, size));
    callRuntime("mero_free_buffer", builder.getVoidTy(), {buffer});
    if (call.arguments.size() > 1) {
      endCallable(*call.arguments[1], comparison);
    }
  }

  llvm::Value *emitSorter(llvm::Value *data, llvm::Value *length, llvm::Value *scratch, Type element,
                          const Callable &comparison, bool hasComparison) {
    llvm::Type *wide = builder.getInt64Ty();
    llvm::Type *lowered = lowerType(element);
    auto number = [&](uint64_t value) { return builder.getInt64(value); };
    auto variable = [&](const std::string &name) { return createTemporary(wide, name); };
    auto read = [&](llvm::Value *address) { return builder.CreateLoad(wide, address); };
    auto at = [&](llvm::Value *base, llvm::Value *index) { return builder.CreateInBoundsGEP(lowered, base, index); };
    auto isAfter = [&](llvm::Value *left, llvm::Value *right) -> llvm::Value * {
      if (!hasComparison) {
        return emitComparison(BinaryOperator::Greater, element, left, right, Span());
      }
      std::vector<llvm::Value *> arguments = {emitCopy(left, element), emitCopy(right, element)};
      arguments.resize(comparison.signature.parameters.size());
      Type result = comparison.signature.result;
      llvm::Value *order = invoke(comparison, arguments);
      return emitComparison(BinaryOperator::Greater, result, order, llvm::Constant::getNullValue(order->getType()),
                            Span());
    };
    auto choose = [&](llvm::Value *condition, llvm::Value *whenTrue, llvm::Value *whenFalse) {
      llvm::Value *chosen = builder.CreateSelect(condition, whenTrue, whenFalse);
#ifndef __EMSCRIPTEN__
      if (auto *select = llvm::dyn_cast<llvm::SelectInst>(chosen)) {
        select->setMetadata(llvm::LLVMContext::MD_unpredictable, llvm::MDNode::get(context, {}));
      }
#endif
      return chosen;
    };
    const uint64_t run = 8;

    llvm::Value *start = variable("start");
    llvm::Value *current = variable("current");
    llvm::Value *hole = variable("hole");
    llvm::Value *held = createTemporary(lowered, "held");
    builder.CreateStore(number(0), start);
    emitLoop([&]() { return builder.CreateICmpULT(read(start), length); }, [&]() {
      llvm::Value *first = read(start);
      llvm::Value *last = builder.CreateBinaryIntrinsic(llvm::Intrinsic::umin,
                                                        builder.CreateAdd(first, number(run)), length);
      builder.CreateStore(builder.CreateAdd(first, number(1)), current);
      emitLoop([&]() { return builder.CreateICmpULT(read(current), last); }, [&]() {
        llvm::Value *position = read(current);
        emitStore(emitLoad(at(data, position), element, elementTag), held, element);
        builder.CreateStore(position, hole);
        llvm::BasicBlock *checkBlock = createBlock("check");
        llvm::BasicBlock *compareBlock = createBlock("compare");
        llvm::BasicBlock *moveBlock = createBlock("move");
        llvm::BasicBlock *placeBlock = createBlock("place");
        jumpTo(checkBlock);
        builder.CreateCondBr(builder.CreateICmpUGT(read(hole), first), compareBlock, placeBlock);
        builder.SetInsertPoint(compareBlock);
        llvm::Value *before = at(data, builder.CreateSub(read(hole), number(1)));
        builder.CreateCondBr(isAfter(emitLoad(before, element, elementTag), emitLoad(held, element)), moveBlock,
                             placeBlock);
        builder.SetInsertPoint(moveBlock);
        emitStore(emitLoad(before, element, elementTag), at(data, read(hole)), element, elementTag);
        builder.CreateStore(builder.CreateSub(read(hole), number(1)), hole);
        builder.CreateBr(checkBlock);
        builder.SetInsertPoint(placeBlock);
        emitStore(emitLoad(held, element), at(data, read(hole)), element, elementTag);
        builder.CreateStore(builder.CreateAdd(position, number(1)), current);
      });
      builder.CreateStore(last, start);
    });

    llvm::Value *source = createTemporary(builder.getPtrTy(), "source");
    llvm::Value *target = createTemporary(builder.getPtrTy(), "target");
    llvm::Value *width = variable("width");
    llvm::Value *left = variable("left");
    llvm::Value *right = variable("right");
    llvm::Value *leftEnd = variable("leftEnd");
    llvm::Value *output = variable("output");
    builder.CreateStore(data, source);
    builder.CreateStore(scratch, target);
    builder.CreateStore(number(run), width);
    llvm::MaybeAlign alignment = module.getDataLayout().getABITypeAlign(lowered);
    emitLoop([&]() { return builder.CreateICmpULT(read(width), length); }, [&]() {
      llvm::Value *from = builder.CreateLoad(builder.getPtrTy(), source);
      llvm::Value *to = builder.CreateLoad(builder.getPtrTy(), target);
      llvm::Value *step = read(width);
      builder.CreateStore(number(0), start);
      emitLoop([&]() { return builder.CreateICmpULT(read(start), length); }, [&]() {
        llvm::Value *first = read(start);
        llvm::Value *middle =
            builder.CreateBinaryIntrinsic(llvm::Intrinsic::umin, builder.CreateAdd(first, step), length);
        llvm::Value *last =
            builder.CreateBinaryIntrinsic(llvm::Intrinsic::umin, builder.CreateAdd(middle, step), length);
        llvm::BasicBlock *orderBlock = createBlock("order");
        llvm::BasicBlock *copyBlock = createBlock("copy");
        llvm::BasicBlock *doubleBlock = createBlock("double");
        llvm::BasicBlock *simpleBlock = createBlock("simple");
        llvm::BasicBlock *nextBlock = createBlock("next");
        llvm::Value *isFull = builder.CreateICmpEQ(builder.CreateSub(last, middle), step);
        builder.CreateCondBr(isFull, orderBlock, simpleBlock);

        builder.SetInsertPoint(orderBlock);
        llvm::Value *isUnordered =
            isAfter(emitLoad(at(from, builder.CreateSub(middle, number(1))), element, elementTag),
                    emitLoad(at(from, middle), element, elementTag));
        builder.CreateCondBr(isUnordered, doubleBlock, copyBlock);

        builder.SetInsertPoint(copyBlock);
        builder.CreateMemCpy(at(to, first), alignment, at(from, first), alignment,
                             builder.CreateMul(builder.CreateSub(last, first), number(sizeOf(element))));
        builder.CreateBr(nextBlock);

        builder.SetInsertPoint(doubleBlock);
        builder.CreateStore(number(0), left);
        builder.CreateStore(number(0), leftEnd);
        builder.CreateStore(number(0), output);
        emitLoop([&]() { return builder.CreateICmpULT(read(output), step); }, [&]() {
          llvm::Value *done = read(output);
          llvm::Value *leftIndex = read(left);
          llvm::Value *leftAddress = at(from, builder.CreateAdd(first, leftIndex));
          llvm::Value *rightAddress = at(from, builder.CreateAdd(middle, builder.CreateSub(done, leftIndex)));
          llvm::Value *leftValue = emitLoad(leftAddress, element, elementTag);
          llvm::Value *rightValue = emitLoad(rightAddress, element, elementTag);
          llvm::Value *takesRight = isAfter(leftValue, rightValue);
          emitStore(choose(takesRight, rightValue, leftValue), at(to, builder.CreateAdd(first, done)), element,
                    elementTag);
          builder.CreateStore(builder.CreateAdd(leftIndex, builder.CreateZExt(builder.CreateNot(takesRight), wide)),
                              left);

          llvm::Value *taken = read(leftEnd);
          llvm::Value *back = builder.CreateSub(done, taken);
          leftAddress = at(from, builder.CreateSub(builder.CreateSub(middle, number(1)), taken));
          rightAddress = at(from, builder.CreateSub(builder.CreateSub(last, number(1)), back));
          leftValue = emitLoad(leftAddress, element, elementTag);
          rightValue = emitLoad(rightAddress, element, elementTag);
          llvm::Value *takesLeft = isAfter(leftValue, rightValue);
          emitStore(choose(takesLeft, leftValue, rightValue),
                    at(to, builder.CreateSub(builder.CreateSub(last, number(1)), done)), element, elementTag);
          builder.CreateStore(builder.CreateAdd(taken, builder.CreateZExt(takesLeft, wide)), leftEnd);
          builder.CreateStore(builder.CreateAdd(done, number(1)), output);
        });
        llvm::Value *isMet = builder.CreateICmpEQ(builder.CreateAdd(read(left), read(leftEnd)), step);
        builder.CreateCondBr(isMet, nextBlock, simpleBlock);

        builder.SetInsertPoint(simpleBlock);
        builder.CreateStore(first, left);
        builder.CreateStore(middle, right);
        builder.CreateStore(first, output);
        emitLoop(
            [&]() {
              return builder.CreateAnd(builder.CreateICmpULT(read(left), middle),
                                       builder.CreateICmpULT(read(right), last));
            },
            [&]() {
              llvm::Value *leftIndex = read(left);
              llvm::Value *rightIndex = read(right);
              llvm::Value *leftAddress = at(from, leftIndex);
              llvm::Value *rightAddress = at(from, rightIndex);
              llvm::Value *leftValue = emitLoad(leftAddress, element, elementTag);
              llvm::Value *rightValue = emitLoad(rightAddress, element, elementTag);
              llvm::Value *takesRight = isAfter(leftValue, rightValue);
              emitStore(choose(takesRight, rightValue, leftValue), at(to, read(output)), element, elementTag);
              llvm::Value *advance = builder.CreateZExt(takesRight, wide);
              builder.CreateStore(builder.CreateAdd(rightIndex, advance), right);
              builder.CreateStore(builder.CreateAdd(leftIndex, builder.CreateXor(advance, number(1))), left);
              builder.CreateStore(builder.CreateAdd(read(output), number(1)), output);
            });
        llvm::Value *size = number(sizeOf(element));
        llvm::Value *leftRest = builder.CreateSub(middle, read(left));
        builder.CreateMemCpy(at(to, read(output)), alignment, at(from, read(left)), alignment,
                             builder.CreateMul(leftRest, size));
        llvm::Value *next = builder.CreateAdd(read(output), leftRest);
        builder.CreateMemCpy(at(to, next), alignment, at(from, read(right)), alignment,
                             builder.CreateMul(builder.CreateSub(last, read(right)), size));
        jumpTo(nextBlock);
        builder.CreateStore(last, start);
      });
      builder.CreateStore(to, source);
      builder.CreateStore(from, target);
      builder.CreateStore(builder.CreateMul(step, number(2)), width);
    });
    return builder.CreateLoad(builder.getPtrTy(), source);
  }

  llvm::Value *emitAssertion(const CastExpression &cast) {
    Type source = cast.operand->type;
    Type target = cast.type;
    llvm::Value *value = emitExpression(*cast.operand);
    std::string message = "this value is not a '" + typeName(target) + "'";
    if (source.kind == TypeKind::Object && isDynamic(source) && target.kind == TypeKind::Object &&
        target.shape->declaration != nullptr) {
      return emitOpen(value, source, target, message, cast.span);
    }
    std::string outer = std::exchange(conversionMessage, message);
    llvm::Value *result = emitConversion(value, source, target, cast.span);
    conversionMessage = outer;
    llvm::Value *isValid = builder.getTrue();
    bool needsCheck = false;
    for (Type base : storedAlternatives(target)) {
      std::vector<Type> literals;
      for (Type member : alternativesOf(target)) {
        if (member.kind == TypeKind::Literal && member.literal->base == base) {
          literals.push_back(member);
        }
      }
      if (literals.empty()) {
        continue;
      }
      needsCheck = true;
      llvm::Value *isBase = emitIsAlternative(result, target, base);
      llvm::Value *inner = emitExtract(result, target, base);
      inner = builder.CreateSelect(isBase, inner, llvm::Constant::getNullValue(inner->getType()));
      llvm::Value *isKnown = builder.CreateNot(isBase);
      for (Type literal : literals) {
        llvm::Value *expected = nullptr;
        if (base == Type::String) {
          expected = emitString(literal.literal->text);
        } else if (base == Type::Boolean) {
          expected = builder.getInt1(literal.literal->isTrue);
        } else {
          expected = llvm::ConstantFP::get(builder.getDoubleTy(), literal.literal->number);
        }
        isKnown = builder.CreateOr(isKnown, emitComparison(BinaryOperator::Equal, base, inner, expected, cast.span));
      }
      isValid = builder.CreateAnd(isValid, isKnown);
    }
    if (needsCheck) {
      emitCheck(isValid, message, cast.span);
    }
    return result;
  }

  static bool hasEveryMember(const Shape &source, const Shape &target) {
    return std::all_of(target.members.begin(), target.members.end(), [&](const Member &wanted) {
      const Member *found = findMember(source, wanted.name);
      return found != nullptr && found->kind != MemberKind::Accessor && found->access == Access::Public &&
             (found->kind == MemberKind::Field || wanted.kind == MemberKind::Method);
    });
  }

  void collectFamily(const ClassStatement &declaration, std::vector<const ClassStatement *> &family) {
    family.push_back(&declaration);
    for (const ClassStatement *derived : declaration.derived) {
      collectFamily(*derived, family);
    }
  }

  llvm::Value *emitOpen(llvm::Value *value, Type source, Type target, const std::string &message, Span span) {
    const ClassStatement &declaration = *target.shape->declaration;
    llvm::Value *object = builder.CreateExtractValue(value, 0);
    llvm::Value *table = builder.CreateExtractValue(value, 1);
    emitLiveCheck(object, span);
    std::vector<const ClassStatement *> family;
    collectFamily(declaration, family);
    for (const ClassStatement *base = declaration.base; base != nullptr; base = base->base) {
      if (hasEveryMember(*base->shape, *source.shape->canonical)) {
        family.push_back(base);
      }
    }
    llvm::Value *isFamily = builder.getFalse();
    for (const ClassStatement *member : family) {
      isFamily = builder.CreateOr(isFamily, builder.CreateICmpEQ(table, interfaceTable(source.shape, member->shape)));
    }
    emitCheck(isFamily, message, span);
    if (declaration.isPolymorphic()) {
      emitCheck(emitIsInstance(object, declaration), message, span);
    }
    return object;
  }

  llvm::Value *emitCall(const CallExpression &call) {
    if (call.callKind == CallKind::Function) {
      return emitFunctionCall(call);
    }
    if (call.callKind == CallKind::Builtin) {
      return emitBuiltin(call);
    }
    if (call.callKind != CallKind::ConsoleLog) {
      return emitObjectCall(call);
    }
    std::vector<std::vector<Part>> arguments;
    size_t mark = scopes.back().size();
    for (const ExpressionPointer &argument : call.arguments) {
      std::vector<Part> parts;
      collectParts(*argument, parts);
      arguments.push_back(std::move(parts));
    }
    dropHolds(mark);
    if (program.usesThreads) {
      callRuntime("mero_lock_output", builder.getVoidTy(), {});
    }
    if (call.isError) {
      callRuntime("mero_print_error", builder.getVoidTy(), {});
    }
    for (size_t index = 0; index < arguments.size(); index++) {
      if (index > 0) {
        callRuntime("mero_print_space", builder.getVoidTy(), {});
      }
      bool joined = isJoined(*call.arguments[index]);
      for (const Part &part : arguments[index]) {
        if (joined && (part.type == Type::Number || part.type == Type::Float32)) {
          llvm::Value *address = createTemporary(partType, "part");
          storePart(part, address);
          callRuntime("mero_print_part", builder.getVoidTy(), {address});
        } else {
          emitPrint(part.value, part.type);
        }
      }
      releaseTemporaries(arguments[index]);
      const Expression &argument = *call.arguments[index];
      if (argument.kind == ExpressionKind::Chain && argument.type.kind == TypeKind::Union &&
          ownsTemporary(*static_cast<const ChainExpression &>(argument).operand)) {
        const Part &part = arguments[index][0];
        forEachAlternative(part.value, part.type, [&](Type member, llvm::Value *inner) {
          if (member == Type::String) {
            emitFree(inner, member, argument.span);
          }
        });
      }
    }
    llvm::Value *result = callRuntime("mero_print_newline", builder.getVoidTy(), {});
    if (program.usesThreads) {
      callRuntime("mero_unlock_output", builder.getVoidTy(), {});
    }
    return result;
  }

  void emitPrint(llvm::Value *value, Type type) {
    if (isNullish(type)) {
      emitPrint(emitString(typeName(type)), Type::String);
      return;
    }
    if (isMixed(type)) {
      forEachAlternative(value, type, [&](Type member, llvm::Value *inner) { emitPrint(inner, underlying(member)); });
      return;
    }
    llvm::Type *result = builder.getVoidTy();
    if (type == Type::String) {
      builder.CreateCall(
          runtimeFunction("mero_print_string", result, {builder.getPtrTy(), builder.getInt64Ty()}),
          {builder.CreateExtractValue(value, 0), textBytes(value)});
      return;
    }
    std::string name = "mero_print_unsigned";
    if (type == Type::Number) {
      name = "mero_print_number";
    } else if (type == Type::Float32) {
      name = "mero_print_float32";
    } else if (type == Type::Boolean) {
      name = "mero_print_boolean";
      value = builder.CreateZExt(value, builder.getInt32Ty());
    } else {
      if (isSigned(type)) {
        name = "mero_print_signed";
      }
      value = builder.CreateIntCast(value, builder.getInt64Ty(), isSigned(type));
    }
    builder.CreateCall(runtimeFunction(name, result, {value->getType()}), {value});
  }

  llvm::Value *emitConversion(llvm::Value *value, Type source, Type target, Span span) {
    if (literalBase(source)) {
      source = underlying(source);
    }
    if (literalBase(target)) {
      target = underlying(target);
    }
    if (source == target) {
      return value;
    }
    if (isMixed(source) || isMixed(target)) {
      return convertMixed(value, source, target, span);
    }
    if (source.kind == TypeKind::Array && target.kind == TypeKind::Array) {
      return value;
    }
    if (source.kind == TypeKind::Tuple && target.kind == TypeKind::FixedArray) {
      llvm::Value *list = createTemporary(lowerType(target), "list");
      for (unsigned index = 0; index < source.alternatives->members.size(); index++) {
        llvm::Value *element = emitConversion(builder.CreateExtractValue(value, index), source.alternatives->members[index],
                                              *target.element, span);
        llvm::Value *address = builder.CreateConstInBoundsGEP1_64(lowerType(*target.element), list, index);
        emitStore(element, address, *target.element, elementTag);
      }
      return list;
    }
    if (source.kind == TypeKind::Tuple) {
      llvm::Value *result = llvm::PoisonValue::get(lowerType(target));
      for (unsigned index = 0; index < source.alternatives->members.size(); index++) {
        llvm::Value *element = emitConversion(builder.CreateExtractValue(value, index), source.alternatives->members[index],
                                              target.alternatives->members[index], span);
        result = builder.CreateInsertValue(result, element, index);
      }
      return result;
    }
    if (isDowncast(source, target)) {
      emitLiveCheck(value, span);
      emitCheck(emitIsInstance(value, *target.shape->declaration), conversionMessage, span);
      return value;
    }
    if (source.kind == TypeKind::Object) {
      return convertObject(value, source, target);
    }
    if (source.kind == TypeKind::Enum) {
      source = underlying(source);
      if (source == target) {
        return value;
      }
    }
    if (target.kind == TypeKind::Slice) {
      Elements elements = emitElements(value, source, span);
      return createPair(elements.data, elements.length);
    }
    bool isSourceFloat = source == Type::Number || source == Type::Float32;
    llvm::Type *lowered = lowerType(target);
    if (isSourceFloat && isInteger(target)) {
      return emitFloatToInteger(value, target, span);
    }
    if (isSourceFloat) {
      return builder.CreateFPCast(value, lowered);
    }
    if (isInteger(target)) {
      return emitIntegerToInteger(value, source, target, span);
    }
    if (isSigned(source)) {
      return builder.CreateSIToFP(value, lowered);
    }
    return builder.CreateUIToFP(value, lowered);
  }

  llvm::Value *emitIntegerToInteger(llvm::Value *value, Type source, Type target, Span span) {
    llvm::Value *result = builder.CreateIntCast(value, lowerType(target), isSigned(source));
    if (!isDebug() || source == Type::Boolean || widensTo(source, target)) {
      return result;
    }
    llvm::Value *restored = builder.CreateIntCast(result, value->getType(), isSigned(target));
    llvm::Value *isValid = builder.CreateICmpEQ(restored, value);
    if (isSigned(source) && !isSigned(target)) {
      llvm::Value *zero = llvm::Constant::getNullValue(value->getType());
      isValid = builder.CreateAnd(isValid, builder.CreateICmpSGE(value, zero));
    } else if (!isSigned(source) && isSigned(target)) {
      llvm::Value *zero = llvm::Constant::getNullValue(result->getType());
      isValid = builder.CreateAnd(isValid, builder.CreateICmpSGE(result, zero));
    }
    emitCheck(isValid, "value does not fit in " + typeName(target), span);
    return result;
  }

  llvm::Value *emitFloatToInteger(llvm::Value *value, Type target, Span span) {
    llvm::Type *wide = builder.getDoubleTy();
    value = builder.CreateFPCast(value, wide);
    if (isDebug()) {
      double lower = 0;
      double upper = std::ldexp(1.0, bitWidth(target));
      if (isSigned(target)) {
        upper = std::ldexp(1.0, bitWidth(target) - 1);
        lower = -upper;
      }
      llvm::Value *whole = builder.CreateUnaryIntrinsic(llvm::Intrinsic::trunc, value);
      llvm::Value *isValid = builder.CreateAnd(builder.CreateFCmpOGE(whole, llvm::ConstantFP::get(wide, lower)),
                                               builder.CreateFCmpOLT(whole, llvm::ConstantFP::get(wide, upper)));
      emitCheck(isValid, "value does not fit in " + typeName(target), span);
    }
    llvm::Intrinsic::ID conversion = llvm::Intrinsic::fptoui_sat;
    if (isSigned(target)) {
      conversion = llvm::Intrinsic::fptosi_sat;
    }
    return builder.CreateIntrinsic(conversion, {lowerType(target), wide}, {value});
  }
};

}

void generateObject(const Program &program, const CodegenOptions &options) {
  Generator(program, options).run();
}

}
