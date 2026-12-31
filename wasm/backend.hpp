#pragma once

#include <compare>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace llvm {

class BasicBlock;
class Constant;
class Function;
class LLVMContext;
class Module;

class Type {
public:
  enum Kind { Void, Integer, Float, Double, Pointer, Struct, Array, Signature, Token };

  LLVMContext *context = nullptr;
  Kind kind = Void;
  unsigned bits = 0;
  std::vector<Type *> elements;
  uint64_t count = 0;

  bool isVoidTy() const { return kind == Void; }
  bool isPointerTy() const { return kind == Pointer; }
  bool isIntegerTy() const { return kind == Integer; }
  bool isIntegerTy(unsigned width) const { return kind == Integer && bits == width; }
  bool isStructTy() const { return kind == Struct; }
  bool isFloatTy() const { return kind == Float; }
  bool isDoubleTy() const { return kind == Double; }
  bool isFloatingPointTy() const { return kind == Float || kind == Double; }
  unsigned getIntegerBitWidth() const { return bits; }
};

class StructType : public Type {
public:
  static StructType *get(LLVMContext &context, const std::vector<Type *> &elements);
  Type *getElementType(unsigned index) const { return elements[index]; }
  unsigned getNumElements() const { return static_cast<unsigned>(elements.size()); }
};

class ArrayType : public Type {
public:
  static ArrayType *get(Type *element, uint64_t count);
};

class FunctionType : public Type {
public:
  static FunctionType *get(Type *result, const std::vector<Type *> &parameters, bool isVariadic);
  static FunctionType *get(Type *result, bool isVariadic) { return get(result, std::vector<Type *>(), isVariadic); }
  Type *getReturnType() const { return elements[0]; }
};

struct Metadata {};

struct MDNode : Metadata {
  struct Operands {
    Operands() {}
    Operands(Metadata *) {}
  };
  static MDNode *get(LLVMContext &, Operands) { return nullptr; }
};

class Value {
public:
  enum Kind { IntegerValue, FloatingValue, NullValue, AggregateValue, GlobalValue, FunctionValue, ArgumentValue, InstructionValue };

  Value(Type *type, Kind kind) : type(type), kind(kind) {}
  virtual ~Value() = default;
  Type *getType() const { return type; }

  Type *type;
  Kind kind;
};

class LLVMContext {
public:
  enum { MD_tbaa, MD_range, MD_noundef, MD_nonnull, MD_invariant_load, MD_dereferenceable, MD_align };

  template <typename Kind>
  Kind *type(Type::Kind kind, unsigned bits, const std::vector<Type *> &elements, uint64_t count) {
    std::shared_ptr<Type> &known = types[{kind, bits, elements, count}];
    if (!known) {
      std::shared_ptr<Kind> created = std::make_shared<Kind>();
      created->context = this;
      created->kind = kind;
      created->bits = bits;
      created->elements = elements;
      created->count = count;
      known = created;
    }
    return static_cast<Kind *>(known.get());
  }

  template <typename Kind>
  Kind *own(Kind *value) {
    values.emplace_back(value);
    return value;
  }

private:
  std::map<std::tuple<Type::Kind, unsigned, std::vector<Type *>, uint64_t>, std::shared_ptr<Type>> types;
  std::vector<std::unique_ptr<Value>> values;
};

struct APInt {
  APInt(unsigned bits, uint64_t value) : bits(bits), value(value) {}
  static APInt getSignedMinValue(unsigned bits) { return APInt(bits, uint64_t(1) << (bits - 1)); }

  unsigned bits;
  uint64_t value;
};

struct Align {
  explicit Align(uint64_t bytes) : bytes(bytes) {}
  auto operator<=>(const Align &) const = default;
  uint64_t bytes;
};

struct MaybeAlign {
  MaybeAlign() {}
  MaybeAlign(Align) {}
};

class Constant : public Value {
public:
  using Value::Value;
  static bool classof(const Value *value) { return value->kind <= FunctionValue; }
  static Constant *getNullValue(Type *type);
  static Constant *getAllOnesValue(Type *type);
};

class ConstantInt : public Constant {
public:
  ConstantInt(Type *type, uint64_t value) : Constant(type, IntegerValue), value(value) {}
  static bool classof(const Value *value) { return value->kind == IntegerValue; }
  static ConstantInt *get(Type *type, uint64_t value, bool isSigned = false);
  static ConstantInt *get(Type *type, const APInt &value) { return get(type, value.value); }
  static ConstantInt *getSigned(Type *type, int64_t value) { return get(type, static_cast<uint64_t>(value)); }
  uint64_t getZExtValue() const { return value; }

  uint64_t value;
};

class ConstantFP : public Constant {
public:
  ConstantFP(Type *type, double value) : Constant(type, FloatingValue), value(value) {}
  static ConstantFP *get(Type *type, double value);
  static ConstantFP *getNaN(Type *type);

  double value;
};

class ConstantPointerNull : public Constant {
public:
  static Constant *get(Type *type) { return getNullValue(type); }
};

class ConstantTokenNone : public Constant {
public:
  static Constant *get(LLVMContext &context);
};

class PoisonValue : public Constant {
public:
  static Constant *get(Type *type) { return getNullValue(type); }
};

class ConstantAggregate : public Constant {
public:
  ConstantAggregate(Type *type, const std::vector<Constant *> &elements)
      : Constant(type, AggregateValue), elements(elements) {}
  static Constant *get(Type *type, const std::vector<Constant *> &elements) {
    return type->context->own(new ConstantAggregate(type, elements));
  }

  std::vector<Constant *> elements;
};

using ConstantStruct = ConstantAggregate;
using ConstantArray = ConstantAggregate;

struct ConstantAsMetadata : Metadata {
  static Metadata *get(Constant *) { return nullptr; }
};

struct GlobalValue {
  enum LinkageTypes { InternalLinkage, ExternalLinkage };
};

class GlobalVariable : public Constant {
public:
  GlobalVariable(Module &module, Type *stored, bool isConstant, GlobalValue::LinkageTypes linkage, Constant *initializer,
                 const std::string &name = "");
  void setInitializer(Constant *value) { initializer = value; }
  void setAlignment(Align) {}

  Type *stored;
  Constant *initializer;
  uint32_t address = 0;
};

class Argument : public Value {
public:
  explicit Argument(Type *type) : Value(type, ArgumentValue) {}

  std::vector<uint32_t> locals;
  uint32_t frameOffset = 0;
};

namespace Intrinsic {
enum ID {
  none,
  coro_begin,
  coro_destroy,
  coro_end,
  coro_free,
  coro_id,
  coro_resume,
  coro_size,
  coro_suspend,
  coro_state,
  coro_signal,
  coro_set_state,
  fabs,
  trunc,
  fptosi_sat,
  fptoui_sat,
  umin,
  sadd_with_overflow,
  uadd_with_overflow,
  ssub_with_overflow,
  usub_with_overflow,
  smul_with_overflow,
  umul_with_overflow,
};
}

struct CmpInst {
  enum Predicate {
    ICMP_EQ, ICMP_NE, ICMP_ULT, ICMP_ULE, ICMP_UGT, ICMP_UGE, ICMP_SLT, ICMP_SLE, ICMP_SGT, ICMP_SGE,
    FCMP_OEQ, FCMP_UNE, FCMP_OLT, FCMP_OLE, FCMP_OGT, FCMP_OGE, FCMP_ONE, FCMP_ORD, FCMP_UNO,
  };
};

class Instruction : public Value {
public:
  enum BinaryOps {
    Add, Sub, Mul, UDiv, SDiv, URem, SRem, Shl, LShr, AShr, And, Or, Xor, FAdd, FSub, FMul, FDiv, FRem,
    Compare, Select, Index, ZExt, SExt, Trunc, FPToSI, SIToFP, UIToFP, FPCast, BitCast, PtrToInt, IntToPtr, FNeg,
    Offset, ExtractValue, InsertValue,
    Alloca, Load, Store, Call, Special, MemoryCopy, MemoryFill, Phi,
    Branch, ConditionalBranch, Switch, Return, Unreachable,
  };

  Instruction(Type *type, BinaryOps operation, const std::vector<Value *> &operands)
      : Value(type, InstructionValue), operation(operation), operands(operands) {}
  static bool classof(const Value *value) { return value->kind == InstructionValue; }
  void setMetadata(unsigned, MDNode *) {}

  BinaryOps operation;
  std::vector<Value *> operands;
  std::vector<BasicBlock *> targets;
  std::vector<uint64_t> cases;
  BasicBlock *parent = nullptr;
  uint64_t number = 0;
  Type *subject = nullptr;
  Intrinsic::ID intrinsic = Intrinsic::none;
  std::vector<uint32_t> locals;
  uint32_t frameOffset = 0;
  unsigned uses = 0;
  bool isShared = false;
  bool isPromoted = false;
};

class LoadInst : public Instruction {
public:
  using Instruction::Instruction;
};

class StoreInst : public Instruction {
public:
  using Instruction::Instruction;
};

class AllocaInst : public Instruction {
public:
  using Instruction::Instruction;
};

class CallInst : public Instruction {
public:
  using Instruction::Instruction;
  Function *getCalledFunction() const;
};

class SwitchInst : public Instruction {
public:
  using Instruction::Instruction;
  void addCase(ConstantInt *value, BasicBlock *target);
};

class PHINode : public Instruction {
public:
  using Instruction::Instruction;
  void addIncoming(Value *value, BasicBlock *block);
};

class BasicBlock : public Value {
public:
  BasicBlock(Type *type, Function *parent) : Value(type, NullValue), parent(parent) {}
  static BasicBlock *Create(LLVMContext &context, const std::string &name, Function *parent);
  Instruction &back() { return *instructions.back(); }
  bool empty() const { return instructions.empty(); }
  int begin() const { return 0; }

  Function *parent;
  std::vector<Instruction *> instructions;
  std::vector<BasicBlock *> predecessors;
  std::vector<BasicBlock *> children;
  BasicBlock *dominator = nullptr;
  int order = -1;
  int weight = 1;
  bool isLoop = false;
  bool isMerge = false;
};

enum class AllocFnKind { Alloc = 1, Free = 2, Uninitialized = 4, Zeroed = 8 };

constexpr AllocFnKind operator|(AllocFnKind left, AllocFnKind right) {
  return static_cast<AllocFnKind>(static_cast<int>(left) | static_cast<int>(right));
}

struct Attribute {
  enum AttrKind { AlwaysInline, NoUnwind, NonNull, NoUndef, NoReturn, Cold, NoAlias, AllocKind, AllocatedPointer };
  template <typename... Arguments>
  static Attribute get(Arguments &&...) { return {}; }
  template <typename... Arguments>
  static Attribute getWithAllocKind(Arguments &&...) { return {}; }
  template <typename... Arguments>
  static Attribute getWithAllocSizeArgs(Arguments &&...) { return {}; }
  template <typename... Arguments>
  static Attribute getWithAlignment(Arguments &&...) { return {}; }
};

struct AttrBuilder {
  explicit AttrBuilder(LLVMContext &) {}
  void addDereferenceableAttr(uint64_t) {}
  void addAlignmentAttr(Align) {}
  void addAttribute(Attribute::AttrKind) {}
};

class Function : public Constant {
public:
  Function(FunctionType *signature, const std::string &name, Module &module);
  static bool classof(const Value *value) { return value->kind == FunctionValue; }
  static Function *Create(FunctionType *signature, GlobalValue::LinkageTypes linkage, const std::string &name,
                          Module &module);
  template <typename... Arguments>
  void addFnAttr(Arguments &&...) {}
  template <typename... Arguments>
  void addRetAttr(Arguments &&...) {}
  template <typename... Arguments>
  void addRetAttrs(Arguments &&...) {}
  template <typename... Arguments>
  void addParamAttr(Arguments &&...) {}
  template <typename... Arguments>
  void addParamAttrs(Arguments &&...) {}
  bool hasFnAttribute(const char *) const { return true; }
  void setPresplitCoroutine() { isCoroutine = true; }
  Argument *getArg(unsigned index) const { return arguments[index]; }
  size_t arg_size() const { return arguments.size(); }
  std::vector<std::reference_wrapper<Argument>> args() const {
    std::vector<std::reference_wrapper<Argument>> result;
    for (Argument *argument : arguments) {
      result.push_back(*argument);
    }
    return result;
  }
  Type *getReturnType() const { return signature->getReturnType(); }
  BasicBlock &getEntryBlock() const { return *blocks.front(); }

  FunctionType *signature;
  std::string name;
  Module *module;
  std::vector<Argument *> arguments;
  std::vector<BasicBlock *> blocks;
  std::vector<AllocaInst *> allocations;
  bool isCoroutine = false;
  uint32_t index = 0;
  uint32_t tableIndex = 0;
};

class FunctionCallee {
public:
  FunctionCallee(Function *function) : function(function) {}
  Value *getCallee() const { return function; }

  Function *function;
};

struct TypeSize {
  uint64_t bytes;
  uint64_t getFixedValue() const { return bytes; }
};

class StructLayout {
public:
  TypeSize getElementOffset(unsigned index) const { return {offsets[index]}; }

  std::vector<uint64_t> offsets;
  uint64_t size = 0;
  uint64_t alignment = 1;
};

class DataLayout {
public:
  TypeSize getTypeAllocSize(const Type *type) const;
  Align getABITypeAlign(const Type *type) const;
  unsigned getPointerSize() const { return 4; }
  const StructLayout *getStructLayout(const Type *type) const;

private:
  mutable std::map<const Type *, StructLayout> layouts;
};

class Module {
public:
  Module(const std::string &, LLVMContext &context) : context(context) {}
  const DataLayout &getDataLayout() const { return layout; }
  FunctionCallee getOrInsertFunction(const std::string &name, FunctionType *signature);
  Function *getFunction(const std::string &name) const;

  LLVMContext &context;
  DataLayout layout;
  std::vector<GlobalVariable *> globals;
  std::vector<Function *> functions;
  std::map<std::string, Function *> names;
};

class MDBuilder {
public:
  explicit MDBuilder(LLVMContext &) {}
  template <typename... Arguments>
  MDNode *createTBAARoot(Arguments &&...) { return nullptr; }
  template <typename... Arguments>
  MDNode *createTBAAScalarTypeNode(Arguments &&...) { return nullptr; }
  template <typename... Arguments>
  MDNode *createTBAAStructTagNode(Arguments &&...) { return nullptr; }
  MDNode *createRange(const APInt &, const APInt &) { return nullptr; }
  MDNode *createLikelyBranchWeights() { return nullptr; }
  MDNode *createUnlikelyBranchWeights() { return nullptr; }
};

class IRBuilderBase {
public:
  using Op = Instruction::BinaryOps;
  using Values = std::vector<Value *>;

  class InsertPointGuard {
  public:
    explicit InsertPointGuard(IRBuilderBase &builder) : builder(builder), block(builder.block) {}
    ~InsertPointGuard() { builder.block = block; }

  private:
    IRBuilderBase &builder;
    BasicBlock *block;
  };

  explicit IRBuilderBase(LLVMContext &context) : context(context) {}
  IRBuilderBase(BasicBlock *block, int) : context(*block->type->context), block(block) {}

  Type *getVoidTy() { return simple(Type::Void); }
  Type *getPtrTy() { return simple(Type::Pointer); }
  Type *getFloatTy() { return simple(Type::Float); }
  Type *getDoubleTy() { return simple(Type::Double); }
  Type *getIntNTy(unsigned bits) { return simple(Type::Integer, bits); }
  Type *getInt1Ty() { return getIntNTy(1); }
  Type *getInt8Ty() { return getIntNTy(8); }
  Type *getInt32Ty() { return getIntNTy(32); }
  Type *getInt64Ty() { return getIntNTy(64); }
  Type *getIntPtrTy(const DataLayout &) { return getInt32Ty(); }
  ConstantInt *getInt1(bool value) { return ConstantInt::get(getInt1Ty(), value); }
  ConstantInt *getTrue() { return getInt1(true); }
  ConstantInt *getFalse() { return getInt1(false); }
  ConstantInt *getInt8(uint8_t value) { return ConstantInt::get(getInt8Ty(), value); }
  ConstantInt *getInt32(uint32_t value) { return ConstantInt::get(getInt32Ty(), value); }
  ConstantInt *getInt64(uint64_t value) { return ConstantInt::get(getInt64Ty(), value); }

  void SetInsertPoint(BasicBlock *target) { block = target; }
  BasicBlock *GetInsertBlock() const { return block; }

  Value *CreateBinOp(Op operation, Value *left, Value *right);
  Value *CreateAdd(Value *left, Value *right, const char * = "") { return CreateBinOp(Op::Add, left, right); }
  Value *CreateNUWAdd(Value *left, Value *right) { return CreateBinOp(Op::Add, left, right); }
  Value *CreateSub(Value *left, Value *right) { return CreateBinOp(Op::Sub, left, right); }
  Value *CreateMul(Value *left, Value *right) { return CreateBinOp(Op::Mul, left, right); }
  Value *CreateUDiv(Value *left, Value *right) { return CreateBinOp(Op::UDiv, left, right); }
  Value *CreateSDiv(Value *left, Value *right) { return CreateBinOp(Op::SDiv, left, right); }
  Value *CreateURem(Value *left, Value *right) { return CreateBinOp(Op::URem, left, right); }
  Value *CreateSRem(Value *left, Value *right) { return CreateBinOp(Op::SRem, left, right); }
  Value *CreateShl(Value *left, Value *right) { return CreateBinOp(Op::Shl, left, right); }
  Value *CreateShl(Value *left, uint64_t right) { return CreateShl(left, ConstantInt::get(left->type, right)); }
  Value *CreateLShr(Value *left, Value *right) { return CreateBinOp(Op::LShr, left, right); }
  Value *CreateLShr(Value *left, uint64_t right) { return CreateLShr(left, ConstantInt::get(left->type, right)); }
  Value *CreateAShr(Value *left, Value *right) { return CreateBinOp(Op::AShr, left, right); }
  Value *CreateAnd(Value *left, Value *right) { return CreateBinOp(Op::And, left, right); }
  Value *CreateAnd(Value *left, uint64_t right) { return CreateAnd(left, ConstantInt::get(left->type, right)); }
  Value *CreateOr(Value *left, Value *right) { return CreateBinOp(Op::Or, left, right); }
  Value *CreateXor(Value *left, Value *right) { return CreateBinOp(Op::Xor, left, right); }
  Value *CreateFAdd(Value *left, Value *right) { return CreateBinOp(Op::FAdd, left, right); }
  Value *CreateFSub(Value *left, Value *right) { return CreateBinOp(Op::FSub, left, right); }
  Value *CreateFMul(Value *left, Value *right) { return CreateBinOp(Op::FMul, left, right); }
  Value *CreateFDiv(Value *left, Value *right) { return CreateBinOp(Op::FDiv, left, right); }
  Value *CreateFRem(Value *left, Value *right) { return CreateBinOp(Op::FRem, left, right); }
  Value *CreateNot(Value *value) { return CreateXor(value, Constant::getAllOnesValue(value->type)); }
  Value *CreateNeg(Value *value) { return CreateSub(Constant::getNullValue(value->type), value); }
  Value *CreateFNeg(Value *value) { return insert(value->type, Op::FNeg, {value}); }

  Value *CreateCmp(CmpInst::Predicate predicate, Value *left, Value *right);
  Value *CreateICmpEQ(Value *left, Value *right) { return CreateCmp(CmpInst::ICMP_EQ, left, right); }
  Value *CreateICmpNE(Value *left, Value *right) { return CreateCmp(CmpInst::ICMP_NE, left, right); }
  Value *CreateICmpULT(Value *left, Value *right) { return CreateCmp(CmpInst::ICMP_ULT, left, right); }
  Value *CreateICmpULE(Value *left, Value *right) { return CreateCmp(CmpInst::ICMP_ULE, left, right); }
  Value *CreateICmpUGT(Value *left, Value *right) { return CreateCmp(CmpInst::ICMP_UGT, left, right); }
  Value *CreateICmpUGE(Value *left, Value *right) { return CreateCmp(CmpInst::ICMP_UGE, left, right); }
  Value *CreateICmpSLT(Value *left, Value *right) { return CreateCmp(CmpInst::ICMP_SLT, left, right); }
  Value *CreateICmpSGT(Value *left, Value *right) { return CreateCmp(CmpInst::ICMP_SGT, left, right); }
  Value *CreateICmpSGE(Value *left, Value *right) { return CreateCmp(CmpInst::ICMP_SGE, left, right); }
  Value *CreateFCmpOEQ(Value *left, Value *right) { return CreateCmp(CmpInst::FCMP_OEQ, left, right); }
  Value *CreateFCmpOLT(Value *left, Value *right) { return CreateCmp(CmpInst::FCMP_OLT, left, right); }
  Value *CreateFCmpOGE(Value *left, Value *right) { return CreateCmp(CmpInst::FCMP_OGE, left, right); }
  Value *CreateFCmpONE(Value *left, Value *right) { return CreateCmp(CmpInst::FCMP_ONE, left, right); }
  Value *CreateFCmpORD(Value *left, Value *right) { return CreateCmp(CmpInst::FCMP_ORD, left, right); }
  Value *CreateFCmpUNO(Value *left, Value *right) { return CreateCmp(CmpInst::FCMP_UNO, left, right); }
  Value *CreateIsNull(Value *value) { return CreateICmpEQ(value, Constant::getNullValue(value->type)); }
  Value *CreateIsNotNull(Value *value) { return CreateICmpNE(value, Constant::getNullValue(value->type)); }
  Value *CreateSelect(Value *condition, Value *whenTrue, Value *whenFalse);

  Value *CreateIntCast(Value *value, Type *type, bool isSigned);
  Value *CreateZExt(Value *value, Type *type) { return CreateIntCast(value, type, false); }
  Value *CreateTrunc(Value *value, Type *type) { return CreateIntCast(value, type, false); }
  Value *CreateFPToSI(Value *value, Type *type) { return insert(type, Op::FPToSI, {value}); }
  Value *CreateSIToFP(Value *value, Type *type) { return insert(type, Op::SIToFP, {value}); }
  Value *CreateUIToFP(Value *value, Type *type) { return insert(type, Op::UIToFP, {value}); }
  Value *CreateFPCast(Value *value, Type *type) { return cast(Op::FPCast, value, type); }
  Value *CreateFPExt(Value *value, Type *type) { return CreateFPCast(value, type); }
  Value *CreateBitCast(Value *value, Type *type) { return cast(Op::BitCast, value, type); }
  Value *CreatePtrToInt(Value *value, Type *type) { return insert(type, Op::PtrToInt, {value}); }
  Value *CreateIntToPtr(Value *value, Type *type) { return insert(type, Op::IntToPtr, {value}); }

  Value *CreateExtractValue(Value *value, unsigned index);
  Value *CreateInsertValue(Value *aggregate, Value *value, unsigned index);
  Value *CreateStructGEP(Type *type, Value *address, unsigned index);
  Value *CreateConstInBoundsGEP1_64(Type *type, Value *address, uint64_t index);
  Value *CreateInBoundsGEP(Type *type, Value *address, Value *index);
  Value *CreateGEP(Type *type, Value *address, Value *index) { return CreateInBoundsGEP(type, address, index); }

  AllocaInst *CreateAlloca(Type *type, Value *, const std::string & = "");
  LoadInst *CreateLoad(Type *type, Value *address) { return insert<LoadInst>(type, Op::Load, {address}); }
  StoreInst *CreateStore(Value *value, Value *address) { return insert<StoreInst>(getVoidTy(), Op::Store, {value, address}); }
  void CreateMemCpy(Value *target, MaybeAlign, Value *source, MaybeAlign, Value *size) { copy(target, source, size); }
  void CreateMemCpy(Value *target, MaybeAlign, Value *source, MaybeAlign, uint64_t size) { copy(target, source, getInt64(size)); }
  void CreateMemMove(Value *target, MaybeAlign, Value *source, MaybeAlign, uint64_t size) { copy(target, source, getInt64(size)); }
  void CreateMemSet(Value *target, Value *byte, Value *size, MaybeAlign) { insert(getVoidTy(), Op::MemoryFill, {target, byte, size}); }
  void CreateMemSet(Value *target, Value *byte, uint64_t size, MaybeAlign alignment) { CreateMemSet(target, byte, getInt64(size), alignment); }
  GlobalVariable *CreateGlobalString(const std::string &text, const std::string &name = "");

  CallInst *CreateCall(FunctionType *type, Value *code, const Values &arguments = {});
  CallInst *CreateCall(FunctionCallee callee, const Values &arguments = {}) {
    return CreateCall(callee.function->signature, callee.function, arguments);
  }
  CallInst *CreateIntrinsic(Intrinsic::ID id, const std::vector<Type *> &types, const Values &arguments);
  Value *CreateBinaryIntrinsic(Intrinsic::ID id, Value *left, Value *right) { return CreateIntrinsic(id, {left->type}, {left, right}); }
  Value *CreateUnaryIntrinsic(Intrinsic::ID id, Value *value) { return CreateIntrinsic(id, {value->type}, {value}); }

  PHINode *CreatePHI(Type *type, unsigned) { return insert<PHINode>(type, Op::Phi, {}); }
  Instruction *CreateBr(BasicBlock *target);
  Instruction *CreateCondBr(Value *condition, BasicBlock *whenTrue, BasicBlock *whenFalse, MDNode * = nullptr);
  SwitchInst *CreateSwitch(Value *value, BasicBlock *otherwise, unsigned = 0);
  Instruction *CreateRet(Value *value) { return insert(getVoidTy(), Op::Return, {value}); }
  Instruction *CreateRetVoid() { return insert(getVoidTy(), Op::Return, {}); }
  Instruction *CreateUnreachable() { return insert(getVoidTy(), Op::Unreachable, {}); }

private:
  Type *simple(Type::Kind kind, unsigned bits = 0) { return context.type<Type>(kind, bits, {}, 0); }
  Value *cast(Op operation, Value *value, Type *type) {
    if (value->type == type) {
      return value;
    }
    return insert(type, operation, {value});
  }
  void copy(Value *target, Value *source, Value *size) { insert(getVoidTy(), Op::MemoryCopy, {target, source, size}); }

  template <typename Kind = Instruction>
  Kind *insert(Type *type, Op operation, const Values &operands) {
    Kind *created = context.own(new Kind(type, operation, operands));
    created->parent = block;
    block->instructions.push_back(created);
    return created;
  }

  LLVMContext &context;
  BasicBlock *block = nullptr;
};

template <int Unused = 0>
class IRBuilder : public IRBuilderBase {
public:
  using IRBuilderBase::IRBuilderBase;
};

template <typename Kind>
Kind *cast(Value *value) {
  return static_cast<Kind *>(value);
}

template <typename Kind>
bool isa(const Value *value) {
  return Kind::classof(value);
}

std::vector<uint8_t> writeProgram(Module &module, const std::vector<uint8_t> &runtime);

}
