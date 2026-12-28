#include "backend.hpp"

#include <algorithm>
#include <limits>

namespace llvm {

namespace {

uint64_t truncate(uint64_t value, unsigned bits) {
  if (bits >= 64) {
    return value;
  }
  return value & ((uint64_t(1) << bits) - 1);
}

int64_t extend(uint64_t value, unsigned bits) {
  if (bits >= 64) {
    return static_cast<int64_t>(value);
  }
  unsigned shift = 64 - bits;
  return static_cast<int64_t>(value << shift) >> shift;
}

Type *elementOf(Type *type, unsigned index) {
  if (type->kind == Type::Array) {
    return type->elements[0];
  }
  return type->elements[index];
}

Constant *elementOf(Constant *value, unsigned index) {
  if (value->kind == Value::AggregateValue) {
    return static_cast<ConstantAggregate *>(value)->elements[index];
  }
  return Constant::getNullValue(elementOf(value->type, index));
}

}

StructType *StructType::get(LLVMContext &context, const std::vector<Type *> &elements) {
  return context.type<StructType>(Struct, 0, elements, 0);
}

ArrayType *ArrayType::get(Type *element, uint64_t count) {
  return element->context->type<ArrayType>(Array, 0, {element}, count);
}

FunctionType *FunctionType::get(Type *result, const std::vector<Type *> &parameters, bool) {
  std::vector<Type *> elements = {result};
  elements.insert(elements.end(), parameters.begin(), parameters.end());
  return result->context->type<FunctionType>(Signature, 0, elements, 0);
}

Constant *Constant::getNullValue(Type *type) {
  if (type->kind == Type::Integer) {
    return ConstantInt::get(type, 0);
  }
  if (type->isFloatingPointTy()) {
    return ConstantFP::get(type, 0);
  }
  return type->context->own(new Constant(type, NullValue));
}

Constant *Constant::getAllOnesValue(Type *type) {
  return ConstantInt::get(type, ~uint64_t(0));
}

ConstantInt *ConstantInt::get(Type *type, uint64_t value, bool) {
  return type->context->own(new ConstantInt(type, truncate(value, type->bits)));
}

ConstantFP *ConstantFP::get(Type *type, double value) {
  return type->context->own(new ConstantFP(type, value));
}

ConstantFP *ConstantFP::getNaN(Type *type) {
  return get(type, std::numeric_limits<double>::quiet_NaN());
}

Constant *ConstantTokenNone::get(LLVMContext &context) {
  return getNullValue(context.type<Type>(Type::Token, 0, {}, 0));
}

GlobalVariable::GlobalVariable(Module &module, Type *stored, bool, GlobalValue::LinkageTypes, Constant *initializer,
                               const std::string &)
    : Constant(module.context.type<Type>(Type::Pointer, 0, {}, 0), Value::GlobalValue), stored(stored),
      initializer(initializer) {
  module.context.own(this);
  module.globals.push_back(this);
}

Function *CallInst::getCalledFunction() const {
  return static_cast<Function *>(operands[0]);
}

void SwitchInst::addCase(ConstantInt *value, BasicBlock *target) {
  cases.push_back(value->value);
  targets.push_back(target);
}

void PHINode::addIncoming(Value *value, BasicBlock *block) {
  operands.push_back(value);
  targets.push_back(block);
}

BasicBlock *BasicBlock::Create(LLVMContext &context, const std::string &, Function *parent) {
  auto *block = context.own(new BasicBlock(context.type<Type>(Type::Void, 0, {}, 0), parent));
  parent->blocks.push_back(block);
  return block;
}

Function::Function(FunctionType *signature, const std::string &name, Module &module)
    : Constant(module.context.type<Type>(Type::Pointer, 0, {}, 0), FunctionValue), signature(signature), name(name),
      module(&module) {
  for (size_t index = 1; index < signature->elements.size(); index++) {
    arguments.push_back(module.context.own(new Argument(signature->elements[index])));
  }
}

Function *Function::Create(FunctionType *signature, GlobalValue::LinkageTypes, const std::string &name, Module &module) {
  auto *function = module.context.own(new Function(signature, name, module));
  module.functions.push_back(function);
  module.names.emplace(name, function);
  return function;
}

FunctionCallee Module::getOrInsertFunction(const std::string &name, FunctionType *signature) {
  if (Function *known = getFunction(name)) {
    return known;
  }
  return Function::Create(signature, GlobalValue::ExternalLinkage, name, *this);
}

Function *Module::getFunction(const std::string &name) const {
  auto known = names.find(name);
  if (known == names.end()) {
    return nullptr;
  }
  return known->second;
}

const StructLayout *DataLayout::getStructLayout(const Type *type) const {
  auto known = layouts.find(type);
  if (known != layouts.end()) {
    return &known->second;
  }
  StructLayout layout;
  for (const Type *element : type->elements) {
    uint64_t alignment = getABITypeAlign(element).bytes;
    layout.size = (layout.size + alignment - 1) / alignment * alignment;
    layout.offsets.push_back(layout.size);
    layout.size += getTypeAllocSize(element).bytes;
    layout.alignment = std::max(layout.alignment, alignment);
  }
  layout.size = (layout.size + layout.alignment - 1) / layout.alignment * layout.alignment;
  return &layouts.emplace(type, layout).first->second;
}

TypeSize DataLayout::getTypeAllocSize(const Type *type) const {
  switch (type->kind) {
  case Type::Integer:
    return {std::max<uint64_t>(type->bits / 8, 1)};
  case Type::Float:
  case Type::Pointer:
    return {4};
  case Type::Double:
    return {8};
  case Type::Struct:
    return {getStructLayout(type)->size};
  case Type::Array:
    return {getTypeAllocSize(type->elements[0]).bytes * type->count};
  default:
    return {0};
  }
}

Align DataLayout::getABITypeAlign(const Type *type) const {
  if (type->kind == Type::Struct) {
    return Align(getStructLayout(type)->alignment);
  }
  if (type->kind == Type::Array) {
    return getABITypeAlign(type->elements[0]);
  }
  return Align(std::max<uint64_t>(getTypeAllocSize(type).bytes, 1));
}

Value *IRBuilderBase::CreateBinOp(Op operation, Value *left, Value *right) {
  if (isa<ConstantInt>(left) && isa<ConstantInt>(right)) {
    uint64_t first = static_cast<ConstantInt *>(left)->value;
    uint64_t second = static_cast<ConstantInt *>(right)->value;
    switch (operation) {
    case Op::Add:
      return ConstantInt::get(left->type, first + second);
    case Op::Sub:
      return ConstantInt::get(left->type, first - second);
    case Op::Mul:
      return ConstantInt::get(left->type, first * second);
    case Op::And:
      return ConstantInt::get(left->type, first & second);
    case Op::Or:
      return ConstantInt::get(left->type, first | second);
    case Op::Xor:
      return ConstantInt::get(left->type, first ^ second);
    default:
      break;
    }
  }
  if (operation == Op::Or && isa<ConstantInt>(left) && static_cast<ConstantInt *>(left)->value == 0) {
    return right;
  }
  return insert(left->type, operation, {left, right});
}

Value *IRBuilderBase::CreateCmp(CmpInst::Predicate predicate, Value *left, Value *right) {
  Instruction *created = insert(getInt1Ty(), Op::Compare, {left, right});
  created->number = predicate;
  return created;
}

Value *IRBuilderBase::CreateSelect(Value *condition, Value *whenTrue, Value *whenFalse) {
  if (isa<ConstantInt>(condition)) {
    if (static_cast<ConstantInt *>(condition)->value != 0) {
      return whenTrue;
    }
    return whenFalse;
  }
  return insert(whenTrue->type, Op::Select, {condition, whenTrue, whenFalse});
}

Value *IRBuilderBase::CreateIntCast(Value *value, Type *type, bool isSigned) {
  if (value->type == type) {
    return value;
  }
  if (isa<ConstantInt>(value)) {
    uint64_t number = static_cast<ConstantInt *>(value)->value;
    if (isSigned) {
      number = static_cast<uint64_t>(extend(number, value->type->bits));
    }
    return ConstantInt::get(type, number);
  }
  if (type->bits < value->type->bits) {
    return insert(type, Op::Trunc, {value});
  }
  if (isSigned) {
    return insert(type, Op::SExt, {value});
  }
  return insert(type, Op::ZExt, {value});
}

Value *IRBuilderBase::CreateExtractValue(Value *value, unsigned index) {
  if (isa<Constant>(value)) {
    return elementOf(static_cast<Constant *>(value), index);
  }
  Instruction *created = insert(elementOf(value->type, index), Op::ExtractValue, {value});
  created->number = index;
  return created;
}

Value *IRBuilderBase::CreateInsertValue(Value *aggregate, Value *value, unsigned index) {
  if (isa<Constant>(aggregate) && isa<Constant>(value) && aggregate->type->kind == Type::Struct) {
    std::vector<Constant *> elements;
    for (unsigned position = 0; position < aggregate->type->elements.size(); position++) {
      elements.push_back(elementOf(static_cast<Constant *>(aggregate), position));
    }
    elements[index] = static_cast<Constant *>(value);
    return ConstantAggregate::get(aggregate->type, elements);
  }
  Instruction *created = insert(aggregate->type, Op::InsertValue, {aggregate, value});
  created->number = index;
  return created;
}

Value *IRBuilderBase::CreateStructGEP(Type *type, Value *address, unsigned index) {
  Instruction *created = insert(getPtrTy(), Op::Offset, {address});
  created->number = block->parent->module->layout.getStructLayout(type)->offsets[index];
  return created;
}

Value *IRBuilderBase::CreateConstInBoundsGEP1_64(Type *type, Value *address, uint64_t index) {
  Instruction *created = insert(getPtrTy(), Op::Offset, {address});
  created->number = block->parent->module->layout.getTypeAllocSize(type).bytes * index;
  return created;
}

Value *IRBuilderBase::CreateInBoundsGEP(Type *type, Value *address, Value *index) {
  Instruction *created = insert(getPtrTy(), Op::Index, {address, index});
  created->number = block->parent->module->layout.getTypeAllocSize(type).bytes;
  return created;
}

AllocaInst *IRBuilderBase::CreateAlloca(Type *type, Value *, const std::string &) {
  auto *created = context.own(new AllocaInst(getPtrTy(), Op::Alloca, {}));
  created->subject = type;
  created->parent = block;
  block->parent->allocations.push_back(created);
  return created;
}

GlobalVariable *IRBuilderBase::CreateGlobalString(const std::string &text, const std::string &) {
  std::vector<Constant *> bytes;
  for (char character : text) {
    bytes.push_back(getInt8(static_cast<uint8_t>(character)));
  }
  bytes.push_back(getInt8(0));
  Type *type = ArrayType::get(getInt8Ty(), bytes.size());
  return new GlobalVariable(*block->parent->module, type, true, GlobalValue::InternalLinkage,
                            ConstantAggregate::get(type, bytes));
}

CallInst *IRBuilderBase::CreateCall(FunctionType *type, Value *code, const Values &arguments) {
  Values operands = {code};
  operands.insert(operands.end(), arguments.begin(), arguments.end());
  auto *created = insert<CallInst>(type->getReturnType(), Op::Call, operands);
  created->subject = type;
  return created;
}

CallInst *IRBuilderBase::CreateIntrinsic(Intrinsic::ID id, const std::vector<Type *> &types, const Values &arguments) {
  Type *type = getVoidTy();
  switch (id) {
  case Intrinsic::coro_begin:
  case Intrinsic::coro_free:
    type = getPtrTy();
    break;
  case Intrinsic::coro_id:
    type = simple(Type::Token);
    break;
  case Intrinsic::coro_suspend:
    type = getInt8Ty();
    break;
  case Intrinsic::coro_state:
  case Intrinsic::coro_signal:
    type = getInt32Ty();
    break;
  case Intrinsic::sadd_with_overflow:
  case Intrinsic::uadd_with_overflow:
  case Intrinsic::ssub_with_overflow:
  case Intrinsic::usub_with_overflow:
  case Intrinsic::smul_with_overflow:
  case Intrinsic::umul_with_overflow:
    type = StructType::get(context, {arguments[0]->type, getInt1Ty()});
    break;
  default:
    if (!types.empty()) {
      type = types[0];
    }
  }
  auto *created = insert<CallInst>(type, Op::Special, arguments);
  created->intrinsic = id;
  return created;
}

Instruction *IRBuilderBase::CreateBr(BasicBlock *target) {
  Instruction *created = insert(getVoidTy(), Op::Branch, {});
  created->targets = {target};
  return created;
}

Instruction *IRBuilderBase::CreateCondBr(Value *condition, BasicBlock *whenTrue, BasicBlock *whenFalse, MDNode *) {
  Instruction *created = insert(getVoidTy(), Op::ConditionalBranch, {condition});
  created->targets = {whenTrue, whenFalse};
  return created;
}

SwitchInst *IRBuilderBase::CreateSwitch(Value *value, BasicBlock *otherwise, unsigned) {
  auto *created = insert<SwitchInst>(getVoidTy(), Op::Switch, {value});
  created->targets = {otherwise};
  return created;
}

}
