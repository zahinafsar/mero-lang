#include "codegen.hpp"

#include <cmath>
#include <functional>
#include <limits>
#include <stdexcept>
#include <unordered_map>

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

namespace trust {

namespace {

const char *targetTriple = "arm64-apple-macosx13.3.0";
const char *baselineCpu = "apple-m1";
const uint64_t arrayHeaderSize = 32;

struct LoopTargets {
  llvm::BasicBlock *breakBlock;
  llvm::BasicBlock *continueBlock;
  size_t scopeDepth;
};

struct Cleanup {
  const Statement *deferred = nullptr;
  const Variable *variable = nullptr;
  Span span;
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
      : program(program), options(options), module("trust", context), builder(context) {
    stringType = llvm::StructType::get(context, {builder.getPtrTy(), builder.getInt64Ty()});
    arrayType = llvm::StructType::get(
        context, {builder.getPtrTy(), builder.getInt64Ty(), builder.getInt64Ty(), builder.getPtrTy()});
    partType = llvm::StructType::get(context, {builder.getInt64Ty(), builder.getInt64Ty(), builder.getInt64Ty()});
    llvm::MDBuilder metadata(context);
    llvm::MDNode *root = metadata.createTBAARoot("trust");
    llvm::MDNode *headerNode = metadata.createTBAAScalarTypeNode("array header", root);
    llvm::MDNode *elementNode = metadata.createTBAAScalarTypeNode("array element", root);
    headerTag = metadata.createTBAAStructTagNode(headerNode, headerNode, 0);
    elementTag = metadata.createTBAAStructTagNode(elementNode, elementNode, 0);
    lengthRange = metadata.createRange(llvm::APInt(64, 0), llvm::APInt(64, static_cast<uint64_t>(maximumLength) + 1));
  }

  void run() {
    std::unique_ptr<llvm::TargetMachine> machine = createMachine();
    module.setTargetTriple(llvm::Triple(targetTriple));
    module.setDataLayout(machine->createDataLayout());
    sourceName = builder.CreateGlobalString(options.sourcePath, "source", 0, &module);

    for (const auto &variable : program.variables) {
      if (variable->isGlobal) {
        llvm::Type *type = lowerType(variable->type);
        storage[variable.get()] =
            new llvm::GlobalVariable(module, type, false, llvm::GlobalValue::InternalLinkage,
                                     llvm::Constant::getNullValue(type), "trust.global." + variable->name);
      }
    }
    for (const FunctionStatement *function : program.functions) {
      declareFunction(*function);
    }
    for (const FunctionStatement *function : program.functions) {
      emitFunction(*function);
    }
    emitMain();

    std::string message;
    llvm::raw_string_ostream stream(message);
    if (llvm::verifyModule(module, &stream)) {
      throw std::runtime_error("internal compiler error: " + stream.str());
    }
    optimize(*machine);
    writeObject(*machine);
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
  llvm::MDNode *headerTag = nullptr;
  llvm::MDNode *elementTag = nullptr;
  llvm::MDNode *lengthRange = nullptr;
  llvm::Value *sourceName = nullptr;
  llvm::Function *currentFunction = nullptr;
  std::unordered_map<const Variable *, llvm::Value *> storage;
  std::unordered_map<const FunctionStatement *, llvm::Function *> functions;
  std::vector<LoopTargets> loops;
  std::vector<std::vector<Cleanup>> scopes;
  llvm::Value *resultAddress = nullptr;

  bool isDebug() const {
    return options.mode == BuildMode::Debug;
  }

  std::unique_ptr<llvm::TargetMachine> createMachine() const {
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
    llvm::Triple triple(targetTriple);
    std::string error;
    const llvm::Target *target = llvm::TargetRegistry::lookupTarget(triple, error);
    if (target == nullptr) {
      throw std::runtime_error(error);
    }
    std::string cpu = baselineCpu;
    if (options.tuneForHost) {
      cpu = llvm::sys::getHostCPUName().str();
    }
    llvm::CodeGenOptLevel level = llvm::CodeGenOptLevel::Aggressive;
    if (isDebug()) {
      level = llvm::CodeGenOptLevel::None;
    }
    std::unique_ptr<llvm::TargetMachine> machine(target->createTargetMachine(
        triple, cpu, "", llvm::TargetOptions(), llvm::Reloc::PIC_, std::nullopt, level));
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

  llvm::Type *lowerType(Type type) {
    switch (type.kind) {
    case TypeKind::Void:
      return builder.getVoidTy();
    case TypeKind::String:
    case TypeKind::Slice:
      return stringType;
    case TypeKind::Array:
    case TypeKind::Allocator:
      return builder.getPtrTy();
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

  llvm::Type *valueType(Type type) {
    if (type.kind == TypeKind::FixedArray) {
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
    return builder.CreateCall(runtimeFunction(name, result, types), arguments);
  }

  llvm::Value *callRuntimeAt(const std::string &name, llvm::Type *result, std::vector<llvm::Value *> arguments,
                             Span span) {
    arguments.push_back(builder.getInt32(static_cast<uint32_t>(span.line)));
    arguments.push_back(builder.getInt32(static_cast<uint32_t>(span.column)));
    return callRuntime(name, result, arguments);
  }

  llvm::AllocaInst *createTemporary(llvm::Type *type, const std::string &name) {
    llvm::BasicBlock &entry = currentFunction->getEntryBlock();
    llvm::IRBuilder<> entryBuilder(&entry, entry.begin());
    return entryBuilder.CreateAlloca(type, nullptr, name);
  }

  llvm::Value *emitLoad(llvm::Value *address, Type type, llvm::MDNode *tag = nullptr) {
    if (type.kind == TypeKind::FixedArray) {
      return address;
    }
    llvm::LoadInst *load = builder.CreateLoad(lowerType(type), address);
    load->setMetadata(llvm::LLVMContext::MD_tbaa, tag);
    if (type.kind == TypeKind::Array) {
      llvm::Metadata *size = llvm::ConstantAsMetadata::get(builder.getInt64(arrayHeaderSize));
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
    if (type.kind == TypeKind::FixedArray) {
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

  void declareFunction(const FunctionStatement &function) {
    std::vector<llvm::Type *> parameters;
    llvm::Type *result = lowerType(*function.returnType);
    if (function.returnType->kind == TypeKind::FixedArray) {
      parameters.push_back(builder.getPtrTy());
      result = builder.getVoidTy();
    }
    for (const Parameter &parameter : function.parameters) {
      parameters.push_back(valueType(parameter.type));
    }
    auto *type = llvm::FunctionType::get(result, parameters, false);
    auto *lowered =
        llvm::Function::Create(type, llvm::GlobalValue::InternalLinkage, "trust." + function.name, module);
    lowered->addFnAttr(llvm::Attribute::NoUnwind);
    lowered->addFnAttr("probe-stack", "inline-asm");
    unsigned offset = lowered->arg_size() - static_cast<unsigned>(function.parameters.size());
    for (size_t index = 0; index < function.parameters.size(); index++) {
      if (function.parameters[index].type.kind == TypeKind::Array) {
        lowered->addParamAttrs(static_cast<unsigned>(index) + offset, arrayAttributes());
      }
    }
    if (function.returnType->kind == TypeKind::Array) {
      lowered->addRetAttrs(arrayAttributes());
    }
    functions[&function] = lowered;
  }

  llvm::BasicBlock *createBlock(const std::string &name) {
    return llvm::BasicBlock::Create(context, name, currentFunction);
  }

  llvm::AllocaInst *createLocal(const Variable &variable) {
    return createTemporary(lowerType(variable.type), variable.name);
  }

  void startFunction(llvm::Function *function) {
    currentFunction = function;
    loops.clear();
    scopes.clear();
    resultAddress = nullptr;
    builder.SetInsertPoint(createBlock("entry"));
  }

  void emitFunction(const FunctionStatement &function) {
    llvm::Function *lowered = functions.at(&function);
    startFunction(lowered);
    unsigned offset = 0;
    if (function.returnType->kind == TypeKind::FixedArray) {
      resultAddress = lowered->getArg(0);
      offset = 1;
    }
    for (size_t index = 0; index < function.parameters.size(); index++) {
      const Variable &variable = *function.parameters[index].variable;
      llvm::Value *argument = lowered->getArg(static_cast<unsigned>(index) + offset);
      if (variable.type.kind == TypeKind::FixedArray) {
        storage[&variable] = argument;
        continue;
      }
      llvm::AllocaInst *local = createLocal(variable);
      storage[&variable] = local;
      builder.CreateStore(argument, local);
    }
    emitStatement(*function.body);
    if (*function.returnType == Type::Void) {
      builder.CreateRetVoid();
    } else {
      builder.CreateUnreachable();
    }
  }

  void emitMain() {
    auto *type = llvm::FunctionType::get(builder.getInt32Ty(), false);
    auto *main = llvm::Function::Create(type, llvm::GlobalValue::ExternalLinkage, "main", module);
    main->addFnAttr(llvm::Attribute::NoUnwind);
    main->addFnAttr("probe-stack", "inline-asm");
    startFunction(main);
    callRuntime("trust_start", builder.getVoidTy(), {builder.getInt32(isDebug()), sourceName});
    scopes.emplace_back();
    for (const StatementPointer &statement : program.statements) {
      if (statement->kind != StatementKind::Function) {
        emitStatement(*statement);
      }
    }
    emitCleanups(0);
    scopes.pop_back();
    callRuntime("trust_finish", builder.getVoidTy(), {});
    builder.CreateRet(builder.getInt32(0));
  }

  void jumpTo(llvm::BasicBlock *block) {
    builder.CreateBr(block);
    builder.SetInsertPoint(block);
  }

  void startUnreachableBlock() {
    builder.SetInsertPoint(createBlock("unreachable"));
  }

  void emitStatement(const Statement &statement) {
    switch (statement.kind) {
    case StatementKind::Empty:
    case StatementKind::Function:
      return;
    case StatementKind::Expression:
      emitExpression(*static_cast<const ExpressionStatement &>(statement).expression);
      return;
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
      scopes.back().push_back({static_cast<const DeferStatement &>(statement).body.get(), nullptr, statement.span});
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
      emitCleanups(loops.back().scopeDepth);
      builder.CreateBr(loops.back().breakBlock);
      startUnreachableBlock();
      return;
    case StatementKind::Continue:
      emitCleanups(loops.back().scopeDepth);
      builder.CreateBr(loops.back().continueBlock);
      startUnreachableBlock();
      return;
    }
  }

  void emitCleanups(size_t depth) {
    for (size_t scope = scopes.size(); scope > depth; scope--) {
      for (size_t index = scopes[scope - 1].size(); index > 0; index--) {
        Cleanup cleanup = scopes[scope - 1][index - 1];
        if (cleanup.deferred != nullptr) {
          std::vector<LoopTargets> outerLoops = std::exchange(loops, {});
          emitStatement(*cleanup.deferred);
          loops = std::move(outerLoops);
        } else {
          Type type = cleanup.variable->type;
          emitFree(emitLoad(storage.at(cleanup.variable), type), type, cleanup.span);
        }
      }
    }
  }

  void emitForOf(const ForOfStatement &statement) {
    Type type = statement.iterable->type;
    bool isText = type == Type::String;
    Span span = statement.iterable->span;
    llvm::Value *object = emitExpression(*statement.iterable);
    llvm::Value *position = createTemporary(builder.getInt64Ty(), "position");
    llvm::Value *step = createTemporary(builder.getInt64Ty(), "step");
    builder.CreateStore(builder.getInt64(0), position);
    builder.CreateStore(builder.getInt64(1), step);
    llvm::Value *local = createLocal(*statement.variable);
    storage[statement.variable] = local;

    llvm::BasicBlock *conditionBlock = createBlock("condition");
    llvm::BasicBlock *bodyBlock = createBlock("body");
    llvm::BasicBlock *updateBlock = createBlock("update");
    llvm::BasicBlock *endBlock = createBlock("endloop");
    jumpTo(conditionBlock);
    Elements elements = emitElements(object, type, span);
    llvm::Value *index = builder.CreateLoad(builder.getInt64Ty(), position);
    builder.CreateCondBr(builder.CreateICmpULT(index, elements.length), bodyBlock, endBlock);
    builder.SetInsertPoint(bodyBlock);
    if (isText) {
      llvm::Value *start = builder.CreateInBoundsGEP(builder.getInt8Ty(), elements.data, index);
      llvm::Value *width = callRuntime("trust_character_length", builder.getInt64Ty(),
                                       {start, builder.CreateSub(elements.length, index)});
      builder.CreateStore(width, step);
      builder.CreateStore(createPair(start, width), local);
    } else {
      llvm::Value *address = builder.CreateInBoundsGEP(lowerType(*type.element), elements.data, index);
      emitStore(emitLoad(address, *type.element, elementTag), local, *type.element);
    }
    loops.push_back({endBlock, updateBlock, scopes.size()});
    emitStatement(*statement.body);
    loops.pop_back();
    jumpTo(updateBlock);
    llvm::Value *current = builder.CreateLoad(builder.getInt64Ty(), position);
    llvm::Value *amount = builder.getInt64(1);
    if (isText) {
      amount = builder.CreateLoad(builder.getInt64Ty(), step);
    }
    builder.CreateStore(builder.CreateNUWAdd(current, amount), position);
    builder.CreateBr(conditionBlock);
    builder.SetInsertPoint(endBlock);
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
    }
    return load;
  }

  void storeHeader(llvm::Value *value, llvm::Value *array, unsigned field) {
    builder.CreateStore(value, headerField(array, field))->setMetadata(llvm::LLVMContext::MD_tbaa, headerTag);
  }

  void emitLiveCheck(llvm::Value *memory, Span span) {
    if (isDebug() && !llvm::isa<llvm::Constant>(memory)) {
      callRuntimeAt("trust_check_memory", builder.getVoidTy(), {memory}, span);
    }
  }

  Elements emitElements(llvm::Value *object, Type type, Span span) {
    if (type.kind == TypeKind::FixedArray) {
      return {object, builder.getInt64(type.length)};
    }
    if (type.kind == TypeKind::Array) {
      emitLiveCheck(object, span);
      return {loadHeader(object, DataField), loadHeader(object, LengthField)};
    }
    llvm::Value *data = builder.CreateExtractValue(object, 0);
    emitLiveCheck(data, span);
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
              [&]() { callRuntimeAt("trust_panic_bounds", builder.getVoidTy(), {index, length}, span); });
  }

  Place emitPlace(const Expression &target) {
    Place place;
    place.type = target.type;
    place.span = target.span;
    if (target.kind == ExpressionKind::Identifier) {
      place.address = storage.at(static_cast<const IdentifierExpression &>(target).variable);
      return place;
    }
    const auto &index = static_cast<const IndexExpression &>(target);
    ExpressionKind kind = index.object->kind;
    place.objectType = index.object->type;
    if (place.objectType.kind == TypeKind::FixedArray &&
        (kind == ExpressionKind::Identifier || kind == ExpressionKind::Index)) {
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
    llvm::Value *object = place.object;
    if (place.base) {
      object = emitAddress(*place.base);
    }
    Elements elements = emitElements(object, place.objectType, place.span);
    emitBounds(place.index, elements.length, place.span);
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
    return elementTag;
  }

  llvm::Value *emitIndex(const IndexExpression &index) {
    Place place = emitPlace(index);
    llvm::Value *address = emitAddress(place);
    if (place.objectType == Type::String) {
      return createPair(address, builder.getInt64(1));
    }
    return emitLoad(address, index.type, elementTag);
  }

  llvm::Value *emitArray(const ArrayExpression &array) {
    Type element = *array.type.element;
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
      result = callArrayRuntime("trust_create_array",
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

  llvm::Value *emitNew(const NewExpression &expression) {
    if (expression.type.kind == TypeKind::FixedArray) {
      llvm::Value *result = createTemporary(lowerType(expression.type), "zeroed");
      builder.CreateMemSet(result, builder.getInt8(0), sizeOf(expression.type),
                           module.getDataLayout().getABITypeAlign(lowerType(expression.type)));
      return result;
    }
    llvm::Value *length = emitPosition(*expression.arguments[0], "a length");
    return callArrayRuntime("trust_new_array", {length, builder.getInt64(sizeOf(*expression.type.element))},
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
  }

  static bool isJoined(const Expression &expression) {
    if (expression.type != Type::String) {
      return false;
    }
    if (expression.kind == ExpressionKind::Template || expression.kind == ExpressionKind::Binary) {
      return true;
    }
    return expression.kind == ExpressionKind::Call &&
           static_cast<const CallExpression &>(expression).builtin == Builtin::ToString;
  }

  static bool ownsTemporary(const Expression &expression) {
    if (isJoined(expression)) {
      return true;
    }
    if (expression.kind != ExpressionKind::Call) {
      return false;
    }
    Builtin builtin = static_cast<const CallExpression &>(expression).builtin;
    return builtin == Builtin::Join || builtin == Builtin::Replace;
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
        callRuntimeAt("trust_join", stringType, {storageAddress, builder.getInt64(parts.size())}, span);
    releaseTemporaries(parts);
    return result;
  }

  llvm::Value *emitJoined(const Expression &expression) {
    std::vector<Part> parts;
    collectParts(expression, parts);
    return emitJoin(parts, expression.span);
  }

  void emitFree(llvm::Value *value, Type type, Span span) {
    if (type == Type::String) {
      callRuntimeAt("trust_free_string", builder.getVoidTy(),
                    {builder.CreateExtractValue(value, 0), builder.CreateExtractValue(value, 1)}, span);
    } else if (type == Type::Allocator) {
      callRuntimeAt("trust_free_arena", builder.getVoidTy(), {value}, span);
    } else {
      callRuntimeAt("trust_free_array", builder.getVoidTy(), {value}, span);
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
      callRuntimeAt("trust_grow_array", builder.getVoidTy(), {array, builder.getInt64(sizeOf(element))}, call.span);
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
    if (call.builtin == Builtin::ToString) {
      return emitJoined(call);
    }
    if (call.builtin == Builtin::Push) {
      return emitPush(call);
    }
    if (call.builtin == Builtin::Pop) {
      return emitPop(call);
    }
    const std::vector<ExpressionPointer> &arguments = call.arguments;
    llvm::Type *nothing = builder.getVoidTy();
    llvm::Type *pointer = builder.getPtrTy();
    llvm::Type *wide = builder.getInt64Ty();
    if (call.builtin == Builtin::CreateArena) {
      return callRuntimeAt("trust_create_arena", pointer, {}, call.span);
    }
    if (call.builtin == Builtin::GetAllocator) {
      return callRuntime("trust_get_allocator", pointer, {});
    }
    llvm::Value *first = emitExpression(*arguments[0]);
    Type type = arguments[0]->type;
    if (call.builtin == Builtin::Free) {
      emitFree(first, type, call.span);
      return nullptr;
    }
    if (call.builtin == Builtin::ResetArena) {
      return callRuntimeAt("trust_reset_arena", nothing, {first}, call.span);
    }
    if (call.builtin == Builtin::SetAllocator) {
      return callRuntimeAt("trust_set_allocator", pointer, {first}, call.span);
    }

    std::vector<llvm::Value *> values;
    bool takesPositions = call.builtin == Builtin::Slice || call.builtin == Builtin::View;
    for (size_t index = 1; index < arguments.size(); index++) {
      if (call.builtin == Builtin::CharCodeAt) {
        values.push_back(emitPosition(*arguments[index], "an index"));
      } else if (takesPositions || (call.builtin == Builtin::IndexOf && index == 2)) {
        values.push_back(emitPosition(*arguments[index], ""));
      } else {
        llvm::Value *text = emitExpression(*arguments[index]);
        llvm::Value *data = builder.CreateExtractValue(text, 0);
        emitLiveCheck(data, arguments[index]->span);
        values.push_back(data);
        values.push_back(builder.CreateExtractValue(text, 1));
      }
    }
    Elements elements = emitElements(first, type, call.span);
    if (call.builtin == Builtin::CharCodeAt) {
      emitBounds(values[0], elements.length, call.span);
      llvm::Value *address = builder.CreateInBoundsGEP(builder.getInt8Ty(), elements.data, values[0]);
      llvm::LoadInst *load = builder.CreateLoad(builder.getInt8Ty(), address);
      load->setMetadata(llvm::LLVMContext::MD_tbaa, elementTag);
      return emitNatural(builder.CreateZExt(load, wide), call.type);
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
      return callRuntime("trust_view", stringType, operands);
    }
    case Builtin::Trim:
      return callRuntime("trust_trim", stringType, operands);
    case Builtin::ToNumber:
      return callRuntime("trust_parse_number", builder.getDoubleTy(), operands);
    case Builtin::Split:
      operands.insert(operands.end(), values.begin(), values.end());
      return callArrayRuntime("trust_split", operands, call.span);
    case Builtin::Replace:
      operands.insert(operands.end(), values.begin(), values.end());
      return callRuntimeAt("trust_replace", stringType, operands, call.span);
    case Builtin::IndexOf:
    case Builtin::Includes: {
      if (values.size() == 2) {
        values.push_back(builder.getInt64(0));
      }
      operands.insert(operands.end(), values.begin(), values.end());
      llvm::Value *position = callRuntime("trust_index_of", wide, operands);
      if (call.builtin == Builtin::Includes) {
        return builder.CreateICmpSGE(position, builder.getInt64(0));
      }
      return emitNatural(position, call.type);
    }
    case Builtin::StartsWith:
    case Builtin::EndsWith: {
      std::string name = "trust_starts_with";
      if (call.builtin == Builtin::EndsWith) {
        name = "trust_ends_with";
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
      return callRuntimeAt("trust_join_array", stringType, operands, call.span);
    }
    default:
      throw std::runtime_error("internal compiler error: unexpected built-in function");
    }
  }

  void emitVariables(const VariableStatement &statement) {
    for (const Declarator &declarator : statement.declarators) {
      llvm::Value *value = emitExpression(*declarator.initializer);
      const Variable *variable = declarator.variable;
      if (!variable->isGlobal) {
        storage[variable] = createLocal(*variable);
      }
      emitStore(value, storage.at(variable), variable->type);
      if (variable->isUsing) {
        scopes.back().push_back({nullptr, variable, declarator.span});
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
    loops.push_back({endBlock, conditionBlock, scopes.size()});
    emitStatement(*statement.body);
    loops.pop_back();
    builder.CreateBr(conditionBlock);
    builder.SetInsertPoint(endBlock);
  }

  void emitFor(const ForStatement &statement) {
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
    loops.push_back({endBlock, updateBlock, scopes.size()});
    emitStatement(*statement.body);
    loops.pop_back();
    jumpTo(updateBlock);
    if (statement.update) {
      emitExpression(*statement.update);
    }
    builder.CreateBr(conditionBlock);
    builder.SetInsertPoint(endBlock);
  }

  void emitReturn(const ReturnStatement &statement) {
    llvm::Value *value = nullptr;
    if (statement.value) {
      value = emitExpression(*statement.value);
    }
    if (resultAddress != nullptr) {
      emitStore(value, resultAddress, statement.value->type);
      value = nullptr;
    }
    emitCleanups(0);
    if (value == nullptr || value->getType()->isVoidTy()) {
      builder.CreateRetVoid();
    } else {
      builder.CreateRet(value);
    }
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
      callRuntimeAt("trust_panic", builder.getVoidTy(), {builder.CreateGlobalString(message)}, span);
    });
  }

  llvm::Value *emitTruthiness(llvm::Value *value, Type type) {
    if (type == Type::Boolean) {
      return value;
    }
    if (type == Type::String) {
      return builder.CreateICmpNE(builder.CreateExtractValue(value, 1), builder.getInt64(0));
    }
    if (isSequence(type) || type == Type::Allocator) {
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
    if (isInteger(type)) {
      return llvm::ConstantInt::get(lowerType(type), static_cast<uint64_t>(constant.integer), isSigned(type));
    }
    return llvm::ConstantFP::get(lowerType(type), constant.value);
  }

  llvm::Value *emitExpression(const Expression &expression) {
    if (expression.constant) {
      return emitConstant(*expression.constant, expression.type);
    }
    switch (expression.kind) {
    case ExpressionKind::Boolean:
      return builder.getInt1(static_cast<const BooleanExpression &>(expression).value);
    case ExpressionKind::String:
      return emitString(static_cast<const StringExpression &>(expression).value);
    case ExpressionKind::Identifier: {
      const Variable *variable = static_cast<const IdentifierExpression &>(expression).variable;
      if (variable->constant) {
        return emitConstant(*variable->constant, variable->type);
      }
      return emitLoad(storage.at(variable), variable->type);
    }
    case ExpressionKind::Unary:
      return emitUnary(static_cast<const UnaryExpression &>(expression));
    case ExpressionKind::Binary: {
      const auto &binary = static_cast<const BinaryExpression &>(expression);
      if (binary.type == Type::String) {
        return emitJoined(binary);
      }
      llvm::Value *left = emitExpression(*binary.left);
      llvm::Value *right = emitExpression(*binary.right);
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
      return emitCall(static_cast<const CallExpression &>(expression));
    case ExpressionKind::Cast: {
      const auto &cast = static_cast<const CastExpression &>(expression);
      return emitConversion(emitExpression(*cast.operand), cast.operand->type, cast.type, cast.span);
    }
    case ExpressionKind::Member: {
      const auto &member = static_cast<const MemberExpression &>(expression);
      llvm::Value *object = emitExpression(*member.object);
      return emitNatural(emitElements(object, member.object->type, member.span).length, member.type);
    }
    case ExpressionKind::Index:
      return emitIndex(static_cast<const IndexExpression &>(expression));
    case ExpressionKind::Array:
      return emitArray(static_cast<const ArrayExpression &>(expression));
    case ExpressionKind::New:
      return emitNew(static_cast<const NewExpression &>(expression));
    case ExpressionKind::Template:
      return emitJoined(expression);
    case ExpressionKind::Number:
      break;
    }
    throw std::runtime_error("internal compiler error: unexpected expression");
  }

  llvm::Value *emitString(const std::string &text) {
    llvm::Constant *data = builder.CreateGlobalString(text);
    return llvm::ConstantStruct::get(stringType, {data, builder.getInt64(text.size())});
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
    return builder.CreateIntrinsic(llvm::Intrinsic::aarch64_fjcvtzs, {value});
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
    llvm::Value *length = builder.CreateExtractValue(right, 1);
    llvm::Value *otherLength = builder.CreateExtractValue(left, 1);
    llvm::Value *sameLength = builder.CreateICmpEQ(otherLength, length);
    if (!llvm::isa<llvm::ConstantInt>(length)) {
      length = otherLength;
    }
    llvm::BasicBlock *startBlock = builder.GetInsertBlock();
    llvm::BasicBlock *compareBlock = createBlock("compare");
    llvm::BasicBlock *endBlock = createBlock("endcompare");
    builder.CreateCondBr(sameLength, compareBlock, endBlock);
    builder.SetInsertPoint(compareBlock);
    llvm::Value *difference =
        callRuntime("memcmp", builder.getInt32Ty(),
                    {builder.CreateExtractValue(left, 0), builder.CreateExtractValue(right, 0), length});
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
    llvm::Value *order = callRuntime("trust_string_compare", builder.getInt32Ty(),
                                     {builder.CreateExtractValue(left, 0), builder.CreateExtractValue(left, 1),
                                      builder.CreateExtractValue(right, 0), builder.CreateExtractValue(right, 1)});
    return emitComparison(operation, Type::Number32, order, builder.getInt32(0), span);
  }

  llvm::Value *emitComparison(BinaryOperator operation, Type type, llvm::Value *left, llvm::Value *right,
                              Span span) {
    if (type == Type::String) {
      return emitTextComparison(operation, left, right, span);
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
      llvm::FunctionCallee power = runtimeFunction("trust_power", wide, {wide, wide});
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
    llvm::Value *left = emitExpression(*logical.left);
    llvm::Value *condition = emitTruthiness(left, logical.left->type);
    llvm::BasicBlock *leftBlock = builder.GetInsertBlock();
    llvm::BasicBlock *rightBlock = createBlock("right");
    llvm::BasicBlock *endBlock = createBlock("endlogical");
    if (logical.isAnd) {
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
    Place place = emitPlace(*assign.target);
    llvm::Value *result = nullptr;
    if (!assign.operation) {
      result = emitExpression(*assign.value);
    } else {
      llvm::Value *current = emitLoad(emitAddress(place), place.type, tagOf(place));
      if (place.type == Type::String) {
        std::vector<Part> parts = {{current, Type::String, false, assign.target->span}};
        emitLiveCheck(builder.CreateExtractValue(current, 0), assign.target->span);
        collectParts(*assign.value, parts);
        result = emitJoin(parts, assign.span);
      } else {
        llvm::Value *operand = emitExpression(*assign.value);
        result = emitBinary(*assign.operation, place.type, current, operand, assign.span);
      }
    }
    emitStore(result, emitAddress(place), place.type, tagOf(place));
    return result;
  }

  llvm::Value *emitUpdate(const UpdateExpression &update) {
    Place place = emitPlace(*update.target);
    llvm::Value *address = emitAddress(place);
    llvm::Value *current = emitLoad(address, place.type, tagOf(place));
    llvm::Value *one = emitConstant(constantFromDouble(1), place.type);
    BinaryOperator operation = BinaryOperator::Subtract;
    if (update.isIncrement) {
      operation = BinaryOperator::Add;
    }
    llvm::Value *result = emitBinary(operation, place.type, current, one, update.span);
    emitStore(result, address, place.type, tagOf(place));
    if (update.isPrefix) {
      return result;
    }
    return current;
  }

  llvm::Value *emitFunctionCall(const CallExpression &call) {
    std::vector<llvm::Value *> arguments;
    llvm::Value *result = nullptr;
    if (call.type.kind == TypeKind::FixedArray) {
      result = createTemporary(lowerType(call.type), "result");
      arguments.push_back(result);
    }
    for (const ExpressionPointer &argument : call.arguments) {
      arguments.push_back(emitCopy(emitExpression(*argument), argument->type));
    }
    llvm::Value *value = builder.CreateCall(functions.at(call.function), arguments);
    if (result != nullptr) {
      return result;
    }
    return value;
  }

  llvm::Value *emitCall(const CallExpression &call) {
    if (call.callKind == CallKind::Function) {
      return emitFunctionCall(call);
    }
    if (call.callKind == CallKind::Builtin) {
      return emitBuiltin(call);
    }
    std::vector<std::vector<Part>> arguments;
    for (const ExpressionPointer &argument : call.arguments) {
      std::vector<Part> parts;
      collectParts(*argument, parts);
      arguments.push_back(std::move(parts));
    }
    for (size_t index = 0; index < arguments.size(); index++) {
      if (index > 0) {
        callRuntime("trust_print_space", builder.getVoidTy(), {});
      }
      bool joined = isJoined(*call.arguments[index]);
      for (const Part &part : arguments[index]) {
        if (joined && (part.type == Type::Number || part.type == Type::Float32)) {
          llvm::Value *address = createTemporary(partType, "part");
          storePart(part, address);
          callRuntime("trust_print_part", builder.getVoidTy(), {address});
        } else {
          emitPrint(part.value, part.type);
        }
      }
      releaseTemporaries(arguments[index]);
    }
    return callRuntime("trust_print_newline", builder.getVoidTy(), {});
  }

  void emitPrint(llvm::Value *value, Type type) {
    llvm::Type *result = builder.getVoidTy();
    if (type == Type::String) {
      builder.CreateCall(
          runtimeFunction("trust_print_string", result, {builder.getPtrTy(), builder.getInt64Ty()}),
          {builder.CreateExtractValue(value, 0), builder.CreateExtractValue(value, 1)});
      return;
    }
    std::string name = "trust_print_unsigned";
    if (type == Type::Number) {
      name = "trust_print_number";
    } else if (type == Type::Float32) {
      name = "trust_print_float32";
    } else if (type == Type::Boolean) {
      name = "trust_print_boolean";
      value = builder.CreateZExt(value, builder.getInt32Ty());
    } else {
      if (isSigned(type)) {
        name = "trust_print_signed";
      }
      value = builder.CreateIntCast(value, builder.getInt64Ty(), isSigned(type));
    }
    builder.CreateCall(runtimeFunction(name, result, {value->getType()}), {value});
  }

  llvm::Value *emitConversion(llvm::Value *value, Type source, Type target, Span span) {
    if (source == target) {
      return value;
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
