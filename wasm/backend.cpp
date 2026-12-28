#include "backend.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace llvm {

namespace {

using Op = Instruction::BinaryOps;

enum ValueType : uint8_t { I32 = 0x7F, I64 = 0x7E, F32 = 0x7D, F64 = 0x7C };

const uint8_t emptyBlock = 0x40;
const uint32_t generatorHeader = 16;
const size_t largestDirectResult = 16;
const size_t largestLocalAggregate = 32;

class Buffer {
public:
  std::vector<uint8_t> bytes;

  void byte(uint8_t value) {
    bytes.push_back(value);
  }

  void append(const std::vector<uint8_t> &other) {
    bytes.insert(bytes.end(), other.begin(), other.end());
  }

  void append(const uint8_t *data, size_t size) {
    bytes.insert(bytes.end(), data, data + size);
  }

  void number(uint64_t value) {
    do {
      uint8_t part = value & 0x7F;
      value >>= 7;
      if (value != 0) {
        part |= 0x80;
      }
      byte(part);
    } while (value != 0);
  }

  void signedNumber(int64_t value) {
    while (true) {
      uint8_t part = value & 0x7F;
      value >>= 7;
      bool isDone = (value == 0 && (part & 0x40) == 0) || (value == -1 && (part & 0x40) != 0);
      if (isDone) {
        byte(part);
        return;
      }
      byte(part | 0x80);
    }
  }

  void raw(uint64_t value, unsigned size) {
    for (unsigned index = 0; index < size; index++) {
      byte(static_cast<uint8_t>(value >> (index * 8)));
    }
  }

  void text(const std::string &value) {
    number(value.size());
    append(reinterpret_cast<const uint8_t *>(value.data()), value.size());
  }

  void sized(const Buffer &content) {
    number(content.bytes.size());
    append(content.bytes);
  }
};

struct Leaf {
  Type *type;
  uint32_t offset;
};

uint8_t valueType(const Type *type) {
  switch (type->kind) {
  case Type::Float:
    return F32;
  case Type::Double:
    return F64;
  case Type::Integer:
    if (type->bits > 32) {
      return I64;
    }
    return I32;
  default:
    return I32;
  }
}

class Layouts {
public:
  explicit Layouts(const DataLayout &layout) : layout(layout) {}

  const std::vector<Leaf> &leavesOf(Type *type) {
    auto known = leaves.find(type);
    if (known != leaves.end()) {
      return known->second;
    }
    std::vector<Leaf> result;
    collect(type, 0, result);
    return leaves.emplace(type, std::move(result)).first->second;
  }

  size_t countLeaves(const Type *type) const {
    if (type->kind == Type::Array) {
      return countLeaves(type->elements[0]) * type->count;
    }
    if (type->kind != Type::Struct) {
      return type->kind != Type::Void && type->kind != Type::Token;
    }
    size_t count = 0;
    for (const Type *element : type->elements) {
      count += countLeaves(element);
    }
    return count;
  }

  size_t firstLeaf(Type *type, uint64_t index) {
    if (type->kind == Type::Array) {
      return leavesOf(type->elements[0]).size() * index;
    }
    size_t first = 0;
    for (uint64_t position = 0; position < index; position++) {
      first += leavesOf(type->elements[position]).size();
    }
    return first;
  }

  uint32_t sizeOf(Type *type) const {
    return static_cast<uint32_t>(layout.getTypeAllocSize(type).bytes);
  }

  uint32_t alignmentOf(Type *type) const {
    return static_cast<uint32_t>(layout.getABITypeAlign(type).bytes);
  }

  const StructLayout &structOf(Type *type) const {
    return *layout.getStructLayout(type);
  }

private:
  const DataLayout &layout;
  std::map<Type *, std::vector<Leaf>> leaves;

  void collect(Type *type, uint32_t offset, std::vector<Leaf> &result) {
    if (type->kind == Type::Struct) {
      const StructLayout &fields = structOf(type);
      for (size_t index = 0; index < type->elements.size(); index++) {
        collect(type->elements[index], offset + static_cast<uint32_t>(fields.offsets[index]), result);
      }
    } else if (type->kind == Type::Array) {
      uint32_t size = sizeOf(type->elements[0]);
      for (uint64_t index = 0; index < type->count; index++) {
        collect(type->elements[0], offset + static_cast<uint32_t>(index) * size, result);
      }
    } else if (type->kind != Type::Void && type->kind != Type::Token) {
      result.push_back({type, offset});
    }
  }
};

struct Section {
  size_t start = 0;
  size_t end = 0;
  uint64_t count = 0;
};

class Runtime {
public:
  explicit Runtime(const std::vector<uint8_t> &bytes) : bytes(bytes) {
    position = 8;
    while (position < bytes.size()) {
      uint8_t id = bytes[position++];
      size_t size = number();
      size_t end = position + size;
      if (id < 16) {
        sections[id] = {position, end, 0};
      }
      position = end;
    }
    for (uint8_t id : {typeSection, importSection, functionSection, globalSection, exportSection, elementSection, codeSection,
                       dataSection}) {
      if (sections[id].end != 0) {
        position = sections[id].start;
        sections[id].count = number();
        sections[id].start = position;
      }
    }
    readImports();
    readTable();
    readGlobals();
    readExports();
  }

  static constexpr uint8_t typeSection = 1;
  static constexpr uint8_t importSection = 2;
  static constexpr uint8_t functionSection = 3;
  static constexpr uint8_t tableSection = 4;
  static constexpr uint8_t memorySection = 5;
  static constexpr uint8_t globalSection = 6;
  static constexpr uint8_t exportSection = 7;
  static constexpr uint8_t elementSection = 9;
  static constexpr uint8_t codeSection = 10;
  static constexpr uint8_t dataSection = 11;
  static constexpr uint8_t dataCountSection = 12;

  const std::vector<uint8_t> &bytes;
  Section sections[16];
  std::map<std::string, uint32_t> functions;
  std::map<std::string, uint32_t> globals;
  uint32_t functionCount = 0;
  uint32_t tableSize = 0;
  uint32_t memoryPages = 0;
  uint32_t maximumPages = 0;

  uint32_t heapBase() const {
    return globalValues[globalNamed("__heap_base")];
  }

  uint32_t functionNamed(const std::string &name) const {
    auto known = functions.find(name);
    if (known == functions.end()) {
      throw std::runtime_error("internal compiler error: the runtime has no " + name);
    }
    return known->second;
  }

  uint32_t globalNamed(const std::string &name) const {
    auto known = globals.find(name);
    if (known == globals.end()) {
      throw std::runtime_error("internal compiler error: the runtime has no " + name);
    }
    return known->second;
  }

private:
  size_t position = 0;
  std::vector<uint32_t> globalValues;

  uint64_t number() {
    uint64_t result = 0;
    unsigned shift = 0;
    while (true) {
      uint8_t part = bytes[position++];
      result |= uint64_t(part & 0x7F) << shift;
      shift += 7;
      if ((part & 0x80) == 0) {
        return result;
      }
    }
  }

  std::string text() {
    size_t size = number();
    std::string result(reinterpret_cast<const char *>(&bytes[position]), size);
    position += size;
    return result;
  }

  void readImports() {
    position = sections[importSection].start;
    for (uint64_t index = 0; index < sections[importSection].count; index++) {
      text();
      text();
      if (bytes[position++] != 0) {
        throw std::runtime_error("internal compiler error: the runtime may only import functions");
      }
      number();
      functionCount++;
    }
    functionCount += static_cast<uint32_t>(sections[functionSection].count);
  }

  void readTable() {
    if (sections[tableSection].end != 0) {
      position = sections[tableSection].start + 3;
      tableSize = static_cast<uint32_t>(number());
    }
    position = sections[memorySection].start + 2;
    memoryPages = static_cast<uint32_t>(number());
    maximumPages = static_cast<uint32_t>(number());
  }

  void readGlobals() {
    position = sections[globalSection].start;
    for (uint64_t index = 0; index < sections[globalSection].count; index++) {
      position += 3;
      globalValues.push_back(static_cast<uint32_t>(number()));
      position++;
    }
  }

  void readExports() {
    position = sections[exportSection].start;
    for (uint64_t index = 0; index < sections[exportSection].count; index++) {
      std::string name = text();
      uint8_t kind = bytes[position++];
      uint32_t target = static_cast<uint32_t>(number());
      if (kind == 0) {
        functions[name] = target;
      } else if (kind == 3) {
        globals[name] = target;
      }
    }
  }
};

struct Shape {
  std::vector<uint8_t> parameters;
  std::vector<uint8_t> results;
  bool returnsThroughPointer = false;
};

class Program {
public:
  Program(Module &module, const Runtime &runtime) : module(module), runtime(runtime), layouts(module.getDataLayout()) {}

  Module &module;
  const Runtime &runtime;
  Layouts layouts;
  std::vector<uint32_t> functionTypes;
  std::vector<Buffer> bodies;
  std::vector<uint32_t> tableEntries;

  uint32_t typeOf(const std::vector<uint8_t> &parameters, const std::vector<uint8_t> &results) {
    auto key = std::make_pair(parameters, results);
    auto known = typeIndexes.find(key);
    if (known != typeIndexes.end()) {
      return known->second;
    }
    uint32_t index = static_cast<uint32_t>(runtime.sections[Runtime::typeSection].count + typeIndexes.size());
    typeIndexes.emplace(key, index);
    types.push_back(key);
    return index;
  }

  Shape shapeOf(FunctionType *type, bool isRuntime) {
    Shape shape;
    const std::vector<Leaf> &results = layouts.leavesOf(type->getReturnType());
    size_t limit = largestDirectResult;
    if (isRuntime) {
      limit = 1;
    }
    if (results.size() > limit) {
      shape.returnsThroughPointer = true;
      shape.parameters.push_back(I32);
    } else {
      for (const Leaf &leaf : results) {
        shape.results.push_back(valueType(leaf.type));
      }
    }
    for (size_t index = 1; index < type->elements.size(); index++) {
      for (const Leaf &leaf : layouts.leavesOf(type->elements[index])) {
        shape.parameters.push_back(valueType(leaf.type));
      }
    }
    return shape;
  }

  uint32_t tableIndexOf(uint32_t function) {
    auto known = tableIndexes.find(function);
    if (known != tableIndexes.end()) {
      return known->second;
    }
    uint32_t index = runtime.tableSize + static_cast<uint32_t>(tableEntries.size());
    tableEntries.push_back(function);
    tableIndexes.emplace(function, index);
    return index;
  }

  std::vector<uint8_t> write();

private:
  std::map<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>, uint32_t> typeIndexes;
  std::vector<std::pair<std::vector<uint8_t>, std::vector<uint8_t>>> types;
  std::map<uint32_t, uint32_t> tableIndexes;

  void writeConstant(Constant *value, uint32_t offset, std::vector<uint8_t> &data);
};

class FunctionWriter {
public:
  FunctionWriter(Program &program, Function &function) : program(program), layouts(program.layouts), function(function) {}

  void write() {
    if (function.isCoroutine) {
      writeGenerator();
      return;
    }
    shape = program.shapeOf(function.signature, false);
    parameterCount = static_cast<uint32_t>(shape.parameters.size());
    uint32_t next = 0;
    if (shape.returnsThroughPointer) {
      resultPointer = next++;
    }
    for (Argument *argument : function.arguments) {
      for (size_t index = 0; index < layouts.leavesOf(argument->type).size(); index++) {
        argument->locals.push_back(next++);
      }
    }
    analyze(&function.getEntryBlock());
    promoteAllocations();
    placeAllocations();
    emitPrologue();
    emitBlocks();
    finish(program.typeOf(shape.parameters, shape.results));
  }

private:
  enum class Label { Loop, Block, If };

  Program &program;
  Layouts &layouts;
  Function &function;
  Shape shape;
  Buffer code;
  std::vector<uint8_t> localTypes;
  std::map<uint8_t, std::vector<uint32_t>> freeLocals;
  std::vector<std::pair<uint8_t, uint32_t>> borrowed;
  std::vector<BasicBlock *> blocks;
  std::vector<std::pair<Label, BasicBlock *>> labels;
  BasicBlock *currentBlock = nullptr;
  uint32_t parameterCount = 0;
  uint32_t resultPointer = 0;
  uint32_t stackLocal = 0;
  uint32_t stackSize = 0;
  uint32_t resultOffset = 0;
  uint32_t dispatchLocal = 0;
  uint32_t generatorLocal = 0;
  uint32_t generatorSize = 0;
  Instruction *frameCreation = nullptr;
  bool usesDispatch = false;
  bool isGeneratorBody = false;

  static Instruction *instructionOf(Value *value) {
    if (value->kind != Value::InstructionValue) {
      return nullptr;
    }
    return static_cast<Instruction *>(value);
  }

  static bool isAlias(const Instruction &instruction) {
    return instruction.operation == Op::Offset || instruction.operation == Op::ExtractValue ||
           instruction.operation == Op::InsertValue;
  }

  static bool isDivision(Op operation) {
    return operation == Op::UDiv || operation == Op::SDiv || operation == Op::URem || operation == Op::SRem;
  }

  static bool isPure(const Instruction &instruction) {
    if (instruction.operation == Op::Special) {
      return instruction.intrinsic >= Intrinsic::fabs;
    }
    return instruction.operation < Op::Offset && !isDivision(instruction.operation) && instruction.operation != Op::FRem;
  }

  bool isInline(const Instruction &instruction) {
    return isPure(instruction) && instruction.uses == 1 && !instruction.isShared &&
           layouts.leavesOf(instruction.type).size() == 1;
  }

  bool isFrame(const Instruction &instruction) const {
    return isGeneratorBody && (&instruction == frameCreation || instruction.intrinsic == Intrinsic::coro_begin);
  }

  uint32_t addLocal(uint8_t type) {
    localTypes.push_back(type);
    return parameterCount + static_cast<uint32_t>(localTypes.size()) - 1;
  }

  uint32_t borrowLocal(uint8_t type) {
    std::vector<uint32_t> &available = freeLocals[type];
    uint32_t local = 0;
    if (available.empty()) {
      local = addLocal(type);
    } else {
      local = available.back();
      available.pop_back();
    }
    borrowed.emplace_back(type, local);
    return local;
  }

  void returnLocals(size_t mark) {
    while (borrowed.size() > mark) {
      freeLocals[borrowed.back().first].push_back(borrowed.back().second);
      borrowed.pop_back();
    }
  }

  void op(uint8_t code_) {
    code.byte(code_);
  }

  void get(uint32_t local) {
    op(0x20);
    code.number(local);
  }

  void set(uint32_t local) {
    op(0x21);
    code.number(local);
  }

  void tee(uint32_t local) {
    op(0x22);
    code.number(local);
  }

  void constant32(uint32_t value) {
    op(0x41);
    code.signedNumber(static_cast<int32_t>(value));
  }

  void constant64(uint64_t value) {
    op(0x42);
    code.signedNumber(static_cast<int64_t>(value));
  }

  void extended(uint8_t code_) {
    op(0xFC);
    code.number(code_);
  }

  void stackPointer(uint8_t code_) {
    op(code_);
    code.number(program.runtime.globalNamed("__stack_pointer"));
  }

  void callRuntime(const std::string &name) {
    op(0x10);
    code.number(program.runtime.functionNamed(name));
  }

  void memory(uint8_t code_, unsigned alignment, uint32_t offset) {
    op(code_);
    code.number(alignment);
    code.number(offset);
  }

  void loadLeaf(const Type *type, uint32_t offset) {
    switch (type->kind) {
    case Type::Float:
      memory(0x2A, 2, offset);
      return;
    case Type::Double:
      memory(0x2B, 3, offset);
      return;
    case Type::Integer:
      if (type->bits <= 8) {
        memory(0x2D, 0, offset);
        return;
      }
      if (type->bits == 16) {
        memory(0x2F, 1, offset);
        return;
      }
      if (type->bits == 64) {
        memory(0x29, 3, offset);
        return;
      }
      break;
    default:
      break;
    }
    memory(0x28, 2, offset);
  }

  void storeLeaf(const Type *type, uint32_t offset) {
    switch (type->kind) {
    case Type::Float:
      memory(0x38, 2, offset);
      return;
    case Type::Double:
      memory(0x39, 3, offset);
      return;
    case Type::Integer:
      if (type->bits <= 8) {
        memory(0x3A, 0, offset);
        return;
      }
      if (type->bits == 16) {
        memory(0x3B, 1, offset);
        return;
      }
      if (type->bits == 64) {
        memory(0x37, 3, offset);
        return;
      }
      break;
    default:
      break;
    }
    memory(0x36, 2, offset);
  }

  void normalize(const Type *type) {
    if (type->bits < 32) {
      constant32((uint32_t(1) << type->bits) - 1);
      op(0x71);
    }
  }

  void signExtend(const Type *type) {
    if (type->bits == 8) {
      op(0xC0);
    } else if (type->bits == 16) {
      op(0xC1);
    } else if (type->bits < 32) {
      constant32(32 - type->bits);
      op(0x74);
      constant32(32 - type->bits);
      op(0x75);
    }
  }

  static bool isWide(const Type *type) {
    return type->kind == Type::Integer && type->bits > 32;
  }

  uint32_t align(uint32_t value, uint32_t alignment) {
    return (value + alignment - 1) / alignment * alignment;
  }

  void visit(BasicBlock *entry) {
    std::vector<std::pair<BasicBlock *, size_t>> path = {{entry, 0}};
    entry->order = 0;
    while (!path.empty()) {
      BasicBlock *block = path.back().first;
      const std::vector<BasicBlock *> &targets = block->back().targets;
      if (path.back().second == targets.size()) {
        blocks.push_back(block);
        path.pop_back();
        continue;
      }
      BasicBlock *target = targets[path.back().second++];
      if (target->order < 0) {
        target->order = 0;
        path.push_back({target, 0});
      }
    }
    std::reverse(blocks.begin(), blocks.end());
    for (size_t index = 0; index < blocks.size(); index++) {
      blocks[index]->order = static_cast<int>(index);
    }
  }

  static BasicBlock *commonDominator(BasicBlock *left, BasicBlock *right) {
    while (left != right) {
      while (left->order > right->order) {
        left = left->dominator;
      }
      while (right->order > left->order) {
        right = right->dominator;
      }
    }
    return left;
  }

  static bool dominates(BasicBlock *upper, BasicBlock *lower) {
    while (lower->order > upper->order) {
      lower = lower->dominator;
    }
    return lower == upper;
  }

  void findDominators() {
    for (BasicBlock *block : blocks) {
      for (BasicBlock *target : block->back().targets) {
        target->predecessors.push_back(block);
      }
    }
    blocks[0]->dominator = blocks[0];
    bool isChanged = true;
    while (isChanged) {
      isChanged = false;
      for (size_t index = 1; index < blocks.size(); index++) {
        BasicBlock *found = nullptr;
        for (BasicBlock *predecessor : blocks[index]->predecessors) {
          if (predecessor->dominator == nullptr) {
            continue;
          }
          if (found == nullptr) {
            found = predecessor;
          } else {
            found = commonDominator(found, predecessor);
          }
        }
        if (blocks[index]->dominator != found) {
          blocks[index]->dominator = found;
          isChanged = true;
        }
      }
    }
    for (BasicBlock *block : blocks) {
      int forward = 0;
      for (BasicBlock *predecessor : block->predecessors) {
        if (predecessor->order < block->order) {
          forward++;
        } else {
          block->isLoop = true;
          usesDispatch = usesDispatch || !dominates(block, predecessor);
        }
      }
      block->isMerge = forward > 1;
    }
    for (size_t index = blocks.size() - 1; index > 0; index--) {
      BasicBlock *block = blocks[index];
      block->dominator->weight += block->weight;
      if (block->isMerge) {
        block->dominator->children.push_back(block);
      }
    }
  }

  void addUse(Value *value, BasicBlock *block, size_t times) {
    Instruction *instruction = instructionOf(value);
    if (instruction == nullptr) {
      return;
    }
    if (isAlias(*instruction)) {
      for (Value *operand : instruction->operands) {
        addUse(operand, block, times);
      }
      return;
    }
    instruction->uses += static_cast<unsigned>(std::min<size_t>(times, 2));
    instruction->isShared = instruction->isShared || instruction->parent != block;
  }

  size_t timesPushed(const Instruction &instruction, size_t operand) {
    switch (instruction.operation) {
    case Op::Load:
      return layouts.countLeaves(instruction.type);
    case Op::Store:
      if (operand == 1) {
        return layouts.countLeaves(instruction.operands[0]->type);
      }
      return 1;
    case Op::Select:
      if (operand == 0) {
        return layouts.leavesOf(instruction.type).size();
      }
      return 1;
    case Op::Compare:
      if (instruction.number >= CmpInst::FCMP_ONE) {
        return 2;
      }
      return 1;
    case Op::Special:
      if (instruction.intrinsic >= Intrinsic::umin) {
        return 2;
      }
      return 1;
    case Op::Switch:
      return 2;
    default:
      return 1;
    }
  }

  void analyze(BasicBlock *entry) {
    visit(entry);
    findDominators();
    for (BasicBlock *block : blocks) {
      for (Instruction *instruction : block->instructions) {
        if (isAlias(*instruction)) {
          continue;
        }
        for (size_t index = 0; index < instruction->operands.size(); index++) {
          if (instruction->operation == Op::Phi) {
            if (instruction->targets[index]->order >= 0) {
              addUse(instruction->operands[index], instruction->targets[index], 1);
            }
          } else {
            addUse(instruction->operands[index], block, timesPushed(*instruction, index));
          }
        }
        if (instruction->operation == Op::Phi) {
          instruction->isShared = true;
        }
        if (instruction->operation == Op::Call && program.shapeOf(signatureOf(*instruction), isRuntimeCall(*instruction)).returnsThroughPointer) {
          resultOffset = std::max(resultOffset, layouts.sizeOf(instruction->type));
        }
      }
    }
  }

  void promoteAllocations() {
    for (AllocaInst *allocation : function.allocations) {
      size_t count = layouts.countLeaves(allocation->subject);
      allocation->isPromoted = count > 0 && count <= largestLocalAggregate;
    }
    auto reject = [](Value *value) {
      if (Instruction *instruction = instructionOf(value)) {
        instruction->isPromoted = false;
      }
    };
    for (BasicBlock *block : blocks) {
      for (Instruction *instruction : block->instructions) {
        for (size_t index = 0; index < instruction->operands.size(); index++) {
          Value *operand = instruction->operands[index];
          Instruction *source = instructionOf(operand);
          if (source == nullptr || source->operation != Op::Alloca) {
            continue;
          }
          bool isWhole = (instruction->operation == Op::Load && instruction->type == source->subject) ||
                         (instruction->operation == Op::Store && index == 1 &&
                          instruction->operands[0]->type == source->subject);
          if (!isWhole) {
            reject(operand);
          }
        }
      }
    }
    for (AllocaInst *allocation : function.allocations) {
      if (allocation->isPromoted) {
        for (const Leaf &leaf : layouts.leavesOf(allocation->subject)) {
          allocation->locals.push_back(addLocal(valueType(leaf.type)));
        }
      }
    }
  }

  void placeAllocations() {
    stackSize = align(resultOffset, 16);
    resultOffset = 0;
    for (AllocaInst *allocation : function.allocations) {
      if (!allocation->isPromoted && !isGeneratorBody) {
        stackSize = align(stackSize, std::max<uint32_t>(layouts.alignmentOf(allocation->subject), 8));
        allocation->frameOffset = stackSize;
        stackSize += layouts.sizeOf(allocation->subject);
      }
    }
    stackSize = align(stackSize, 16);
  }

  void emitPrologue() {
    if (stackSize > 0) {
      stackLocal = addLocal(I32);
      stackPointer(0x23);
      constant32(stackSize);
      op(0x6B);
      tee(stackLocal);
      stackPointer(0x24);
    }
  }

  void emitEpilogue() {
    if (stackSize > 0) {
      get(stackLocal);
      constant32(stackSize);
      op(0x6A);
      stackPointer(0x24);
    }
  }

  void finish(uint32_t type) {
    op(0x00);
    op(0x0B);
    Buffer body;
    std::vector<std::pair<uint32_t, uint8_t>> groups;
    for (uint8_t local : localTypes) {
      if (!groups.empty() && groups.back().second == local) {
        groups.back().first++;
      } else {
        groups.push_back({1, local});
      }
    }
    body.number(groups.size());
    for (const auto &[count, local] : groups) {
      body.number(count);
      body.byte(local);
    }
    body.append(code.bytes);
    program.functionTypes.push_back(type);
    program.bodies.push_back(std::move(body));
  }

  FunctionType *signatureOf(const Instruction &call) const {
    return static_cast<FunctionType *>(call.subject);
  }

  static bool isRuntimeCall(const Instruction &call) {
    return call.operands[0]->kind == Value::FunctionValue && static_cast<Function *>(call.operands[0])->blocks.empty();
  }

  uint32_t pushAddress(Value *value) {
    uint32_t offset = 0;
    while (true) {
      Instruction *instruction = instructionOf(value);
      if (instruction == nullptr) {
        break;
      }
      if (instruction->operation == Op::Offset) {
        offset += static_cast<uint32_t>(instruction->number);
        value = instruction->operands[0];
        continue;
      }
      if (instruction->operation == Op::Alloca) {
        if (isGeneratorBody) {
          get(generatorLocal);
        } else {
          get(stackLocal);
        }
        return offset + instruction->frameOffset;
      }
      break;
    }
    pushLeaf(value, 0);
    return offset;
  }

  void pushConstantLeaf(Constant *value, size_t index) {
    switch (value->kind) {
    case Value::IntegerValue:
      if (isWide(value->type)) {
        constant64(static_cast<ConstantInt *>(value)->value);
      } else {
        constant32(static_cast<uint32_t>(static_cast<ConstantInt *>(value)->value));
      }
      return;
    case Value::FloatingValue: {
      double number = static_cast<ConstantFP *>(value)->value;
      if (value->type->kind == Type::Float) {
        float narrow = static_cast<float>(number);
        uint32_t bits = 0;
        std::memcpy(&bits, &narrow, sizeof bits);
        op(0x43);
        code.raw(bits, 4);
      } else {
        uint64_t bits = 0;
        std::memcpy(&bits, &number, sizeof bits);
        op(0x44);
        code.raw(bits, 8);
      }
      return;
    }
    case Value::AggregateValue:
      for (Constant *element : static_cast<ConstantAggregate *>(value)->elements) {
        size_t count = layouts.leavesOf(element->type).size();
        if (index < count) {
          pushConstantLeaf(element, index);
          return;
        }
        index -= count;
      }
      return;
    case Value::GlobalValue:
      constant32(static_cast<GlobalVariable *>(value)->address);
      return;
    case Value::FunctionValue:
      constant32(program.tableIndexOf(indexOf(*static_cast<Function *>(value))));
      return;
    default:
      pushZero(layouts.leavesOf(value->type)[index].type);
    }
  }

  void pushZero(Type *type) {
    switch (valueType(type)) {
    case I64:
      constant64(0);
      return;
    case F32:
      op(0x43);
      code.raw(0, 4);
      return;
    case F64:
      op(0x44);
      code.raw(0, 8);
      return;
    default:
      constant32(0);
    }
  }

  uint32_t indexOf(const Function &target) const {
    if (target.blocks.empty()) {
      return program.runtime.functionNamed(target.name);
    }
    return target.index;
  }

  void pushLeaf(Value *value, size_t index) {
    if (value->kind == Value::ArgumentValue) {
      auto *argument = static_cast<Argument *>(value);
      if (isGeneratorBody) {
        const Leaf &leaf = layouts.leavesOf(value->type)[index];
        get(generatorLocal);
        loadLeaf(leaf.type, argument->frameOffset + leaf.offset);
      } else {
        get(argument->locals[index]);
      }
      return;
    }
    Instruction *instruction = instructionOf(value);
    if (instruction == nullptr) {
      pushConstantLeaf(static_cast<Constant *>(value), index);
      return;
    }
    if (instruction->operation == Op::ExtractValue) {
      Value *source = instruction->operands[0];
      pushLeaf(source, layouts.firstLeaf(source->type, instruction->number) + index);
      return;
    }
    if (instruction->operation == Op::InsertValue) {
      size_t first = layouts.firstLeaf(instruction->type, instruction->number);
      size_t count = layouts.leavesOf(instruction->operands[1]->type).size();
      if (index >= first && index < first + count) {
        pushLeaf(instruction->operands[1], index - first);
      } else {
        pushLeaf(instruction->operands[0], index);
      }
      return;
    }
    if (instruction->operation == Op::Offset || instruction->operation == Op::Alloca) {
      uint32_t offset = pushAddress(instruction);
      if (offset != 0) {
        constant32(offset);
        op(0x6A);
      }
      return;
    }
    if (isFrame(*instruction)) {
      get(generatorLocal);
      return;
    }
    if (isGeneratorBody && instruction->isShared &&
        (instruction->parent != currentBlock || instruction->operation == Op::Phi)) {
      const Leaf &leaf = layouts.leavesOf(instruction->type)[index];
      get(generatorLocal);
      loadLeaf(leaf.type, instruction->frameOffset + leaf.offset);
      return;
    }
    if (isInline(*instruction)) {
      emitPure(*instruction);
      return;
    }
    get(localsOf(*instruction)[index]);
  }

  void push(Value *value) {
    for (size_t index = 0; index < layouts.leavesOf(value->type).size(); index++) {
      pushLeaf(value, index);
    }
  }

  void pushSigned(Value *value) {
    pushLeaf(value, 0);
    signExtend(value->type);
  }

  const std::vector<uint32_t> &localsOf(Instruction &instruction) {
    if (instruction.locals.empty()) {
      for (const Leaf &leaf : layouts.leavesOf(instruction.type)) {
        if (instruction.isShared && !isGeneratorBody) {
          instruction.locals.push_back(addLocal(valueType(leaf.type)));
        } else {
          instruction.locals.push_back(borrowLocal(valueType(leaf.type)));
        }
      }
    }
    return instruction.locals;
  }

  void keepResult(Instruction &instruction) {
    const std::vector<Leaf> &leaves = layouts.leavesOf(instruction.type);
    if (instruction.uses == 0) {
      for (size_t index = 0; index < leaves.size(); index++) {
        op(0x1A);
      }
      return;
    }
    const std::vector<uint32_t> &locals = localsOf(instruction);
    for (size_t index = leaves.size(); index-- > 0;) {
      set(locals[index]);
    }
    if (!isGeneratorBody || !instruction.isShared) {
      return;
    }
    for (size_t index = 0; index < leaves.size(); index++) {
      get(generatorLocal);
      get(locals[index]);
      storeLeaf(leaves[index].type, instruction.frameOffset + leaves[index].offset);
    }
  }

  void emitBinary(Instruction &instruction) {
    Type *type = instruction.type;
    Op operation = instruction.operation;
    if (operation >= Op::FAdd && operation <= Op::FRem) {
      push(instruction.operands[0]);
      push(instruction.operands[1]);
      if (operation == Op::FRem) {
        if (type->kind == Type::Float) {
          callRuntime("fmodf");
        } else {
          callRuntime("fmod");
        }
        return;
      }
      uint8_t base = 0xA0;
      if (type->kind == Type::Float) {
        base = 0x92;
      }
      op(base + static_cast<uint8_t>(operation - Op::FAdd));
      return;
    }
    static const uint8_t codes[] = {0x6A, 0x6B, 0x6C, 0x6E, 0x6D, 0x70, 0x6F, 0x74, 0x76, 0x75, 0x71, 0x72, 0x73};
    uint8_t code_ = codes[operation];
    if (isWide(type)) {
      push(instruction.operands[0]);
      push(instruction.operands[1]);
      op(code_ + 0x12);
      return;
    }
    bool isSigned = operation == Op::SDiv || operation == Op::SRem;
    if (isSigned || operation == Op::AShr) {
      pushSigned(instruction.operands[0]);
    } else {
      push(instruction.operands[0]);
    }
    if (isSigned) {
      pushSigned(instruction.operands[1]);
    } else {
      push(instruction.operands[1]);
    }
    op(code_);
    bool canOverflow = isSigned || operation == Op::AShr || operation == Op::Add || operation == Op::Sub ||
                       operation == Op::Mul || operation == Op::Shl;
    if (canOverflow) {
      normalize(type);
    }
  }

  void emitCompare(Instruction &instruction) {
    Value *left = instruction.operands[0];
    Value *right = instruction.operands[1];
    if (instruction.number >= CmpInst::FCMP_OEQ) {
      uint8_t base = 0x61;
      if (left->type->kind == Type::Float) {
        base = 0x5B;
      }
      auto compare = [&](Value *first, Value *second, uint8_t code_) {
        push(first);
        push(second);
        op(base + code_);
      };
      switch (instruction.number) {
      case CmpInst::FCMP_OEQ:
        compare(left, right, 0);
        return;
      case CmpInst::FCMP_UNE:
        compare(left, right, 1);
        return;
      case CmpInst::FCMP_OLT:
        compare(left, right, 2);
        return;
      case CmpInst::FCMP_OGT:
        compare(left, right, 3);
        return;
      case CmpInst::FCMP_OLE:
        compare(left, right, 4);
        return;
      case CmpInst::FCMP_OGE:
        compare(left, right, 5);
        return;
      case CmpInst::FCMP_ONE:
        compare(left, right, 2);
        compare(left, right, 3);
        op(0x72);
        return;
      case CmpInst::FCMP_ORD:
        compare(left, left, 0);
        compare(right, right, 0);
        op(0x71);
        return;
      default:
        compare(left, left, 1);
        compare(right, right, 1);
        op(0x72);
        return;
      }
    }
    static const uint8_t codes[] = {0x46, 0x47, 0x49, 0x4D, 0x4B, 0x4F, 0x48, 0x4C, 0x4A, 0x4E};
    uint8_t code_ = codes[instruction.number];
    if (isWide(left->type)) {
      push(left);
      push(right);
      op(code_ + 0x0B);
    } else if (instruction.number >= CmpInst::ICMP_SLT) {
      pushSigned(left);
      pushSigned(right);
      op(code_);
    } else {
      push(left);
      push(right);
      op(code_);
    }
  }

  void emitIndex(Instruction &instruction) {
    push(instruction.operands[0]);
    Value *index = instruction.operands[1];
    if (isWide(index->type)) {
      push(index);
      op(0xA7);
    } else {
      pushSigned(index);
    }
    if (instruction.number != 1) {
      constant32(static_cast<uint32_t>(instruction.number));
      op(0x6C);
    }
    op(0x6A);
  }

  void emitCast(Instruction &instruction) {
    Value *value = instruction.operands[0];
    Type *source = value->type;
    Type *target = instruction.type;
    switch (instruction.operation) {
    case Op::ZExt:
    case Op::PtrToInt:
      push(value);
      if (isWide(target) && !isWide(source)) {
        op(0xAD);
      }
      return;
    case Op::SExt:
      pushSigned(value);
      if (isWide(target)) {
        op(0xAC);
      } else {
        normalize(target);
      }
      return;
    case Op::Trunc:
    case Op::IntToPtr:
      push(value);
      if (isWide(source)) {
        op(0xA7);
      }
      if (target->kind == Type::Integer) {
        normalize(target);
      }
      return;
    case Op::FPToSI:
      push(value);
      emitSaturate(source, target, true);
      if (!isWide(target)) {
        normalize(target);
      }
      return;
    case Op::SIToFP:
    case Op::UIToFP: {
      bool isSigned = instruction.operation == Op::SIToFP;
      if (isSigned && !isWide(source)) {
        pushSigned(value);
      } else {
        push(value);
      }
      uint8_t code_ = 0xB2;
      if (target->kind == Type::Double) {
        code_ = 0xB7;
      }
      if (isWide(source)) {
        code_ += 2;
      }
      if (!isSigned) {
        code_ += 1;
      }
      op(code_);
      return;
    }
    case Op::FPCast:
      push(value);
      if (target->kind == Type::Double) {
        op(0xBB);
      } else {
        op(0xB6);
      }
      return;
    case Op::BitCast:
      push(value);
      if (target->kind == Type::Integer && source->kind == Type::Double) {
        op(0xBD);
      } else if (target->kind == Type::Integer) {
        op(0xBC);
      } else if (target->kind == Type::Double) {
        op(0xBF);
      } else {
        op(0xBE);
      }
      return;
    default:
      push(value);
      if (source->kind == Type::Float) {
        op(0x8C);
      } else {
        op(0x9A);
      }
    }
  }

  void emitSaturate(const Type *source, const Type *target, bool isSigned) {
    uint8_t code_ = 0;
    if (source->kind == Type::Double) {
      code_ += 2;
    }
    if (!isSigned) {
      code_ += 1;
    }
    if (isWide(target)) {
      code_ += 4;
    }
    extended(code_);
  }

  void clamp(uint32_t limit, uint8_t comparison) {
    uint32_t local = borrowLocal(I32);
    tee(local);
    constant32(limit);
    get(local);
    constant32(limit);
    op(comparison);
    op(0x1B);
  }

  void emitClampedConversion(Instruction &instruction, bool isSigned) {
    Type *target = instruction.type;
    push(instruction.operands[0]);
    emitSaturate(instruction.operands[0]->type, target, isSigned);
    if (target->bits >= 32) {
      return;
    }
    if (!isSigned) {
      clamp((uint32_t(1) << target->bits) - 1, 0x49);
      return;
    }
    uint32_t limit = uint32_t(1) << (target->bits - 1);
    clamp(limit - 1, 0x48);
    clamp(0 - limit, 0x4A);
    normalize(target);
  }

  void emitPure(Instruction &instruction) {
    Op operation = instruction.operation;
    if (operation <= Op::Xor || (operation >= Op::FAdd && operation <= Op::FRem)) {
      emitBinary(instruction);
    } else if (operation == Op::Compare) {
      emitCompare(instruction);
    } else if (operation == Op::Select) {
      for (size_t index = 0; index < layouts.leavesOf(instruction.type).size(); index++) {
        pushLeaf(instruction.operands[1], index);
        pushLeaf(instruction.operands[2], index);
        push(instruction.operands[0]);
        op(0x1B);
      }
    } else if (operation == Op::Index) {
      emitIndex(instruction);
    } else if (operation == Op::Special) {
      emitArithmetic(instruction);
    } else {
      emitCast(instruction);
    }
  }

  void emitArithmetic(Instruction &instruction) {
    Value *left = instruction.operands[0];
    bool isFloat = left->type->kind == Type::Float;
    switch (instruction.intrinsic) {
    case Intrinsic::fabs:
      push(left);
      if (isFloat) {
        op(0x8B);
      } else {
        op(0x99);
      }
      return;
    case Intrinsic::trunc:
      push(left);
      if (isFloat) {
        op(0x8F);
      } else {
        op(0x9D);
      }
      return;
    case Intrinsic::fptosi_sat:
      emitClampedConversion(instruction, true);
      return;
    case Intrinsic::fptoui_sat:
      emitClampedConversion(instruction, false);
      return;
    case Intrinsic::umin:
      push(left);
      push(instruction.operands[1]);
      push(left);
      push(instruction.operands[1]);
      if (isWide(left->type)) {
        op(0x54);
      } else {
        op(0x49);
      }
      op(0x1B);
      return;
    default:
      emitOverflow(instruction);
    }
  }

  void emitOverflow(Instruction &instruction) {
    Value *left = instruction.operands[0];
    Value *right = instruction.operands[1];
    Type *type = left->type;
    bool isSigned = instruction.intrinsic == Intrinsic::sadd_with_overflow ||
                    instruction.intrinsic == Intrinsic::ssub_with_overflow ||
                    instruction.intrinsic == Intrinsic::smul_with_overflow;
    uint8_t offset = 0;
    if (instruction.intrinsic == Intrinsic::ssub_with_overflow || instruction.intrinsic == Intrinsic::usub_with_overflow) {
      offset = 1;
    } else if (instruction.intrinsic == Intrinsic::smul_with_overflow ||
               instruction.intrinsic == Intrinsic::umul_with_overflow) {
      offset = 2;
    }
    if (type->bits == 64) {
      emitWideOverflow(left, right, offset, isSigned);
      return;
    }
    uint32_t wide = borrowLocal(I64);
    for (Value *operand : {left, right}) {
      if (isSigned) {
        pushSigned(operand);
        op(0xAC);
      } else {
        push(operand);
        op(0xAD);
      }
    }
    op(0x7C + offset);
    tee(wide);
    op(0xA7);
    normalize(type);
    get(wide);
    if (isSigned) {
      get(wide);
      constant64(64 - type->bits);
      op(0x86);
      constant64(64 - type->bits);
      op(0x87);
      op(0x52);
    } else {
      constant64(type->bits);
      op(0x88);
      constant64(0);
      op(0x52);
    }
  }

  void emitWideOverflow(Value *left, Value *right, uint8_t offset, bool isSigned) {
    uint32_t result = borrowLocal(I64);
    push(left);
    push(right);
    op(0x7C + offset);
    tee(result);
    if (offset == 2) {
      if (isSigned) {
        push(left);
        constant64(uint64_t(1) << 31);
        op(0x7C);
        push(right);
        constant64(uint64_t(1) << 31);
        op(0x7C);
      } else {
        push(left);
        push(right);
      }
      op(0x84);
      constant64(32);
      op(0x88);
      op(0x50);
      op(0x04);
      op(I32);
      constant32(0);
      op(0x05);
      push(left);
      push(right);
      if (isSigned) {
        callRuntime("trust_multiply_overflows");
      } else {
        callRuntime("trust_multiply_overflows_unsigned");
      }
      op(0x0B);
      return;
    }
    if (!isSigned) {
      if (offset == 1) {
        push(left);
        push(right);
      } else {
        get(result);
        push(left);
      }
      op(0x54);
      return;
    }
    push(left);
    if (offset == 1) {
      push(right);
    } else {
      get(result);
    }
    op(0x85);
    if (offset == 1) {
      push(left);
    } else {
      push(right);
    }
    get(result);
    op(0x85);
    op(0x83);
    constant64(0);
    op(0x53);
  }

  void emitLoad(Instruction &instruction) {
    Instruction *source = instructionOf(instruction.operands[0]);
    const std::vector<Leaf> &leaves = layouts.leavesOf(instruction.type);
    if (source != nullptr && source->isPromoted) {
      for (uint32_t local : source->locals) {
        get(local);
      }
    } else {
      for (const Leaf &leaf : leaves) {
        uint32_t offset = pushAddress(instruction.operands[0]);
        loadLeaf(leaf.type, offset + leaf.offset);
      }
    }
    keepResult(instruction);
  }

  void emitStore(Instruction &instruction) {
    Value *value = instruction.operands[0];
    Value *address = instruction.operands[1];
    Instruction *target = instructionOf(address);
    if (target != nullptr && target->isPromoted) {
      push(value);
      for (size_t index = target->locals.size(); index-- > 0;) {
        set(target->locals[index]);
      }
      return;
    }
    if (value->kind == Value::NullValue && layouts.countLeaves(value->type) > 4) {
      pushLeaf(address, 0);
      constant32(0);
      constant32(layouts.sizeOf(value->type));
      extended(11);
      op(0x00);
      return;
    }
    const std::vector<Leaf> &leaves = layouts.leavesOf(value->type);
    for (size_t index = 0; index < leaves.size(); index++) {
      uint32_t offset = pushAddress(address);
      pushLeaf(value, index);
      storeLeaf(leaves[index].type, offset + leaves[index].offset);
    }
  }

  void pushSize(Value *size) {
    push(size);
    if (isWide(size->type)) {
      op(0xA7);
    }
  }

  void emitCall(Instruction &instruction) {
    if (isFrame(instruction)) {
      return;
    }
    bool isRuntime = isRuntimeCall(instruction);
    Shape called = program.shapeOf(signatureOf(instruction), isRuntime);
    if (called.returnsThroughPointer) {
      get(stackLocal);
    }
    for (size_t index = 1; index < instruction.operands.size(); index++) {
      push(instruction.operands[index]);
    }
    Value *code_ = instruction.operands[0];
    if (code_->kind == Value::FunctionValue) {
      op(0x10);
      code.number(indexOf(*static_cast<Function *>(code_)));
    } else {
      push(code_);
      op(0x11);
      code.number(program.typeOf(called.parameters, called.results));
      op(0x00);
    }
    if (called.returnsThroughPointer) {
      for (const Leaf &leaf : layouts.leavesOf(instruction.type)) {
        get(stackLocal);
        loadLeaf(leaf.type, leaf.offset);
      }
    }
    keepResult(instruction);
  }

  void emitSpecial(Instruction &instruction) {
    switch (instruction.intrinsic) {
    case Intrinsic::coro_resume:
    case Intrinsic::coro_destroy: {
      Value *frame = instruction.operands[0];
      uint32_t local = borrowLocal(I32);
      push(frame);
      tee(local);
      constant32(instruction.intrinsic == Intrinsic::coro_destroy);
      get(local);
      loadLeaf(frame->type, 0);
      op(0x11);
      code.number(program.typeOf({I32, I32}, {}));
      op(0x00);
      return;
    }
    case Intrinsic::coro_free:
      get(generatorLocal);
      keepResult(instruction);
      return;
    case Intrinsic::coro_state:
      get(generatorLocal);
      memory(0x28, 2, 4);
      keepResult(instruction);
      return;
    case Intrinsic::coro_signal:
      get(1);
      keepResult(instruction);
      return;
    case Intrinsic::coro_set_state:
      get(generatorLocal);
      constant32(static_cast<uint32_t>(instruction.number));
      memory(0x36, 2, 4);
      return;
    default:
      return;
    }
  }

  void emitInstruction(Instruction &instruction) {
    if (isAlias(instruction) || isInline(instruction)) {
      return;
    }
    if (isPure(instruction)) {
      if (instruction.uses > 0) {
        emitPure(instruction);
        keepResult(instruction);
      }
      return;
    }
    switch (instruction.operation) {
    case Op::Load:
      emitLoad(instruction);
      return;
    case Op::Store:
      emitStore(instruction);
      return;
    case Op::Call:
      emitCall(instruction);
      return;
    case Op::Special:
      emitSpecial(instruction);
      return;
    case Op::MemoryCopy:
      push(instruction.operands[0]);
      push(instruction.operands[1]);
      pushSize(instruction.operands[2]);
      extended(10);
      op(0x00);
      op(0x00);
      return;
    case Op::MemoryFill:
      push(instruction.operands[0]);
      push(instruction.operands[1]);
      pushSize(instruction.operands[2]);
      extended(11);
      op(0x00);
      return;
    case Op::Phi:
      return;
    default:
      emitBinary(instruction);
      keepResult(instruction);
    }
  }

  void emitReturn(Instruction &instruction) {
    if (!isGeneratorBody && !instruction.operands.empty()) {
      Value *value = instruction.operands[0];
      if (shape.returnsThroughPointer) {
        const std::vector<Leaf> &leaves = layouts.leavesOf(value->type);
        for (size_t index = 0; index < leaves.size(); index++) {
          get(resultPointer);
          pushLeaf(value, index);
          storeLeaf(leaves[index].type, leaves[index].offset);
        }
      } else {
        push(value);
      }
    }
    emitEpilogue();
    op(0x0F);
  }

  void movePhis(BasicBlock *source, BasicBlock *target) {
    std::vector<Instruction *> moved;
    for (Instruction *instruction : target->instructions) {
      if (instruction->operation != Op::Phi) {
        break;
      }
      for (size_t index = 0; index < instruction->targets.size(); index++) {
        if (instruction->targets[index] == source) {
          push(instruction->operands[index]);
          moved.push_back(instruction);
          break;
        }
      }
    }
    for (size_t index = moved.size(); index-- > 0;) {
      Instruction &phi = *moved[index];
      if (!isGeneratorBody) {
        const std::vector<uint32_t> &locals = localsOf(phi);
        for (size_t leaf = locals.size(); leaf-- > 0;) {
          set(locals[leaf]);
        }
        continue;
      }
      const std::vector<Leaf> &leaves = layouts.leavesOf(phi.type);
      std::vector<uint32_t> locals;
      for (const Leaf &leaf : leaves) {
        locals.push_back(borrowLocal(valueType(leaf.type)));
      }
      for (size_t leaf = leaves.size(); leaf-- > 0;) {
        set(locals[leaf]);
      }
      for (size_t leaf = 0; leaf < leaves.size(); leaf++) {
        get(generatorLocal);
        get(locals[leaf]);
        storeLeaf(leaves[leaf].type, phi.frameOffset + leaves[leaf].offset);
      }
    }
  }

  void jump(Label kind, BasicBlock *block) {
    for (size_t index = labels.size(); index-- > 0;) {
      if (labels[index].first == kind && labels[index].second == block) {
        op(0x0C);
        code.number(labels.size() - 1 - index);
        return;
      }
    }
    throw std::runtime_error("internal compiler error: a jump has no target");
  }

  BasicBlock *branch(BasicBlock *source, BasicBlock *target) {
    movePhis(source, target);
    if (usesDispatch) {
      constant32(static_cast<uint32_t>(target->order));
      set(dispatchLocal);
      jump(Label::Loop, nullptr);
      return nullptr;
    }
    if (target->order <= source->order) {
      jump(Label::Loop, target);
      return nullptr;
    }
    if (target->isMerge) {
      jump(Label::Block, target);
      return nullptr;
    }
    return target;
  }

  void emitArm(BasicBlock *source, BasicBlock *target) {
    op(0x04);
    op(emptyBlock);
    labels.push_back({Label::If, nullptr});
    emitTree(branch(source, target));
    labels.pop_back();
    op(0x0B);
  }

  BasicBlock *emitBody(BasicBlock *block) {
    BasicBlock *outer = currentBlock;
    currentBlock = block;
    size_t mark = borrowed.size();
    for (size_t index = 0; index + 1 < block->instructions.size(); index++) {
      emitInstruction(*block->instructions[index]);
    }
    BasicBlock *next = emitEnd(block, block->back());
    returnLocals(mark);
    currentBlock = outer;
    return next;
  }

  BasicBlock *emitEnd(BasicBlock *block, Instruction &last) {
    switch (last.operation) {
    case Op::Branch:
      return branch(block, last.targets[0]);
    case Op::ConditionalBranch: {
      BasicBlock *nested = last.targets[0];
      BasicBlock *rest = last.targets[1];
      push(last.operands[0]);
      if (!nested->isMerge && !nested->isLoop && nested->weight > rest->weight) {
        op(0x45);
        std::swap(nested, rest);
      }
      emitArm(block, nested);
      return branch(block, rest);
    }
    case Op::Switch:
      for (size_t index = 0; index < last.cases.size(); index++) {
        push(last.operands[0]);
        constant32(static_cast<uint32_t>(last.cases[index]));
        op(0x46);
        emitArm(block, last.targets[index + 1]);
      }
      return branch(block, last.targets[0]);
    case Op::Return:
      emitReturn(last);
      return nullptr;
    case Op::Unreachable:
      op(0x00);
      return nullptr;
    default:
      throw std::runtime_error("internal compiler error: a block has no end");
    }
  }

  BasicBlock *emitWithin(BasicBlock *block, size_t child) {
    if (child == block->children.size()) {
      return emitBody(block);
    }
    BasicBlock *following = block->children[child];
    op(0x02);
    op(emptyBlock);
    labels.push_back({Label::Block, following});
    emitTree(emitWithin(block, child + 1));
    labels.pop_back();
    op(0x0B);
    return following;
  }

  void emitTree(BasicBlock *block) {
    while (block != nullptr) {
      if (!block->isLoop) {
        block = emitWithin(block, 0);
        continue;
      }
      op(0x03);
      op(emptyBlock);
      labels.push_back({Label::Loop, block});
      emitTree(emitWithin(block, 0));
      labels.pop_back();
      op(0x0B);
      return;
    }
  }

  void emitDispatch() {
    dispatchLocal = addLocal(I32);
    op(0x03);
    op(emptyBlock);
    labels.push_back({Label::Loop, nullptr});
    for (size_t index = blocks.size(); index-- > 0;) {
      op(0x02);
      op(emptyBlock);
      labels.push_back({Label::Block, blocks[index]});
    }
    get(dispatchLocal);
    op(0x0E);
    code.number(blocks.size() - 1);
    for (size_t index = 0; index < blocks.size(); index++) {
      code.number(index);
    }
    for (BasicBlock *block : blocks) {
      labels.pop_back();
      op(0x0B);
      emitBody(block);
    }
    labels.pop_back();
    op(0x0B);
  }

  void emitBlocks() {
    if (usesDispatch) {
      emitDispatch();
    } else {
      emitTree(blocks[0]);
    }
  }

  BasicBlock *splitSuspends() {
    LLVMContext &context = function.module->context;
    IRBuilderBase builder(context);
    BasicBlock *start = function.blocks.front();
    BasicBlock *entry = BasicBlock::Create(context, "", &function);
    builder.SetInsertPoint(entry);
    SwitchInst *choice = builder.CreateSwitch(builder.CreateIntrinsic(Intrinsic::coro_state, {}, {}), start);
    size_t count = function.blocks.size();
    for (size_t index = 0; index < count; index++) {
      BasicBlock *block = function.blocks[index];
      if (block->instructions.size() < 2) {
        continue;
      }
      Instruction *suspend = block->instructions[block->instructions.size() - 2];
      if (suspend->operation != Op::Special || suspend->intrinsic != Intrinsic::coro_suspend) {
        continue;
      }
      Instruction *targets = block->instructions.back();
      block->instructions.resize(block->instructions.size() - 2);
      uint32_t state = static_cast<uint32_t>(choice->cases.size()) + 1;
      builder.SetInsertPoint(block);
      builder.CreateIntrinsic(Intrinsic::coro_set_state, {}, {})->number = state;
      builder.CreateBr(targets->targets[0]);
      BasicBlock *resumed = BasicBlock::Create(context, "", &function);
      builder.SetInsertPoint(resumed);
      builder.CreateCondBr(builder.CreateIntrinsic(Intrinsic::coro_signal, {}, {}), targets->targets[2], targets->targets[1]);
      choice->addCase(builder.getInt32(state), resumed);
    }
    return entry;
  }

  Value *findResult() const {
    for (BasicBlock *block : function.blocks) {
      if (!block->empty() && block->instructions.back()->operation == Op::Return) {
        return block->instructions.back()->operands[0];
      }
    }
    return nullptr;
  }

  void placeInFrame() {
    generatorSize = generatorHeader;
    auto place = [this](Type *type) {
      generatorSize = align(generatorSize, std::max<uint32_t>(layouts.alignmentOf(type), 8));
      uint32_t offset = generatorSize;
      generatorSize += layouts.sizeOf(type);
      return offset;
    };
    for (Argument *argument : function.arguments) {
      argument->frameOffset = place(argument->type);
    }
    for (AllocaInst *allocation : function.allocations) {
      allocation->frameOffset = place(allocation->subject);
    }
    for (BasicBlock *block : blocks) {
      for (Instruction *instruction : block->instructions) {
        if (instruction->isShared && !isAlias(*instruction)) {
          instruction->frameOffset = place(instruction->type);
        }
      }
    }
    generatorSize = align(generatorSize, 16);
  }

  void writeGenerator() {
    Value *result = findResult();
    BasicBlock *entry = splitSuspends();
    for (Instruction *instruction : function.blocks.front()->instructions) {
      if (instruction->intrinsic == Intrinsic::coro_begin) {
        frameCreation = instructionOf(instruction->operands[1]);
      }
    }
    isGeneratorBody = true;
    parameterCount = 2;
    generatorLocal = 0;
    analyze(entry);
    placeInFrame();
    placeAllocations();
    emitPrologue();
    emitBlocks();
    Buffer body = std::move(code);
    std::vector<uint8_t> bodyLocals = std::move(localTypes);

    code = Buffer();
    localTypes.clear();
    freeLocals.clear();
    borrowed.clear();
    currentBlock = nullptr;
    shape = program.shapeOf(function.signature, false);
    parameterCount = static_cast<uint32_t>(shape.parameters.size());
    stackSize = 0;
    generatorLocal = addLocal(I32);
    uint32_t next = 0;
    if (shape.returnsThroughPointer) {
      resultPointer = next++;
    }
    constant64(generatorSize);
    for (size_t index = 2; index < frameCreation->operands.size(); index++) {
      push(frameCreation->operands[index]);
    }
    callRuntime(static_cast<Function *>(frameCreation->operands[0])->name);
    tee(generatorLocal);
    constant32(program.tableIndexOf(function.index + 1));
    memory(0x36, 2, 0);
    get(generatorLocal);
    constant32(0);
    memory(0x36, 2, 4);
    for (Argument *argument : function.arguments) {
      for (const Leaf &leaf : layouts.leavesOf(argument->type)) {
        get(generatorLocal);
        get(next++);
        storeLeaf(leaf.type, argument->frameOffset + leaf.offset);
      }
    }
    get(generatorLocal);
    constant32(0);
    op(0x10);
    code.number(function.index + 1);
    const std::vector<Leaf> &leaves = layouts.leavesOf(result->type);
    for (size_t index = 0; index < leaves.size(); index++) {
      if (shape.returnsThroughPointer) {
        get(resultPointer);
        pushLeaf(result, index);
        storeLeaf(leaves[index].type, leaves[index].offset);
      } else {
        pushLeaf(result, index);
      }
    }
    op(0x0F);
    finish(program.typeOf(shape.parameters, shape.results));

    code = std::move(body);
    localTypes = std::move(bodyLocals);
    finish(program.typeOf({I32, I32}, {}));
  }
};

void Program::writeConstant(Constant *value, uint32_t offset, std::vector<uint8_t> &data) {
  auto write = [&](uint64_t bits, uint32_t size) {
    for (uint32_t index = 0; index < size; index++) {
      data[offset + index] = static_cast<uint8_t>(bits >> (index * 8));
    }
  };
  switch (value->kind) {
  case Value::IntegerValue:
    write(static_cast<ConstantInt *>(value)->value, layouts.sizeOf(value->type));
    return;
  case Value::FloatingValue: {
    double number = static_cast<ConstantFP *>(value)->value;
    uint64_t bits = 0;
    if (value->type->kind == Type::Float) {
      float narrow = static_cast<float>(number);
      std::memcpy(&bits, &narrow, sizeof narrow);
    } else {
      std::memcpy(&bits, &number, sizeof number);
    }
    write(bits, layouts.sizeOf(value->type));
    return;
  }
  case Value::GlobalValue:
    write(static_cast<GlobalVariable *>(value)->address, 4);
    return;
  case Value::FunctionValue: {
    auto *function = static_cast<Function *>(value);
    uint32_t index = function->index;
    if (function->blocks.empty()) {
      index = runtime.functionNamed(function->name);
    }
    write(tableIndexOf(index), 4);
    return;
  }
  case Value::AggregateValue: {
    const std::vector<Constant *> &elements = static_cast<ConstantAggregate *>(value)->elements;
    for (size_t index = 0; index < elements.size(); index++) {
      uint32_t position = 0;
      if (value->type->kind == Type::Struct) {
        position = static_cast<uint32_t>(layouts.structOf(value->type).offsets[index]);
      } else {
        position = static_cast<uint32_t>(index) * layouts.sizeOf(value->type->elements[0]);
      }
      writeConstant(elements[index], offset + position, data);
    }
    return;
  }
  default:
    return;
  }
}

std::vector<uint8_t> Program::write() {
  uint32_t base = (runtime.heapBase() + 15) / 16 * 16;
  uint32_t end = base;
  for (GlobalVariable *global : module.globals) {
    global->address = end;
    end = (end + layouts.sizeOf(global->stored) + 7) / 8 * 8;
  }
  end = (end + 15) / 16 * 16;

  uint32_t next = runtime.functionCount;
  for (Function *function : module.functions) {
    if (!function->blocks.empty()) {
      function->index = next++;
      if (function->isCoroutine) {
        next++;
      }
    }
  }
  for (size_t index = 0; index < module.functions.size(); index++) {
    if (!module.functions[index]->blocks.empty()) {
      FunctionWriter(*this, *module.functions[index]).write();
    }
  }

  std::vector<uint8_t> data(end - base);
  for (GlobalVariable *global : module.globals) {
    if (global->initializer != nullptr) {
      writeConstant(global->initializer, global->address - base, data);
    }
  }
  while (!data.empty() && data.back() == 0) {
    data.pop_back();
  }

  Buffer start;
  start.byte(0);
  start.byte(0x41);
  start.signedNumber(static_cast<int32_t>(end - runtime.heapBase()));
  start.byte(0x41);
  start.signedNumber(static_cast<int32_t>(tableIndexOf(module.getFunction("trust_main")->index)));
  start.byte(0x10);
  start.number(runtime.functionNamed("trust_run"));
  start.byte(0x0B);
  uint32_t startIndex = next;
  functionTypes.push_back(typeOf({}, {}));
  bodies.push_back(std::move(start));

  Buffer output;
  output.append(runtime.bytes.data(), 8);
  auto emit = [&](uint8_t id, const Buffer &content) {
    output.byte(id);
    output.sized(content);
  };
  auto extend = [&](uint8_t id, uint64_t added, const Buffer &addition) {
    const Section &section = runtime.sections[id];
    Buffer content;
    content.number(section.count + added);
    content.append(runtime.bytes.data() + section.start, section.end - section.start);
    content.append(addition.bytes);
    emit(id, content);
  };

  Buffer added;
  for (const auto &[parameters, results] : types) {
    added.byte(0x60);
    added.number(parameters.size());
    added.append(parameters);
    added.number(results.size());
    added.append(results);
  }
  extend(Runtime::typeSection, types.size(), added);
  extend(Runtime::importSection, 0, Buffer());

  added = Buffer();
  for (uint32_t type : functionTypes) {
    added.number(type);
  }
  extend(Runtime::functionSection, functionTypes.size(), added);

  uint32_t tableEnd = runtime.tableSize + static_cast<uint32_t>(tableEntries.size());
  added = Buffer();
  added.number(1);
  added.byte(0x70);
  added.byte(1);
  added.number(tableEnd);
  added.number(tableEnd);
  emit(Runtime::tableSection, added);

  added = Buffer();
  added.number(1);
  added.byte(1);
  added.number(std::max(runtime.memoryPages, (end + 65535) / 65536));
  added.number(runtime.maximumPages);
  emit(Runtime::memorySection, added);
  extend(Runtime::globalSection, 0, Buffer());

  added = Buffer();
  added.number(4);
  added.text("memory");
  added.byte(2);
  added.number(0);
  added.text("_start");
  added.byte(0);
  added.number(startIndex);
  added.text("trust_flush");
  added.byte(0);
  added.number(runtime.functionNamed("trust_flush"));
  added.text("__stack_pointer");
  added.byte(3);
  added.number(runtime.globalNamed("__stack_pointer"));
  emit(Runtime::exportSection, added);

  added = Buffer();
  added.byte(0);
  added.byte(0x41);
  added.signedNumber(static_cast<int32_t>(runtime.tableSize));
  added.byte(0x0B);
  added.number(tableEntries.size());
  for (uint32_t entry : tableEntries) {
    added.number(entry);
  }
  extend(Runtime::elementSection, 1, added);

  if (runtime.sections[Runtime::dataCountSection].end != 0) {
    added = Buffer();
    added.number(runtime.sections[Runtime::dataSection].count + 1);
    emit(Runtime::dataCountSection, added);
  }

  added = Buffer();
  for (const Buffer &body : bodies) {
    added.sized(body);
  }
  extend(Runtime::codeSection, bodies.size(), added);

  added = Buffer();
  added.byte(0);
  added.byte(0x41);
  added.signedNumber(static_cast<int32_t>(base));
  added.byte(0x0B);
  added.number(data.size());
  added.append(data);
  extend(Runtime::dataSection, 1, added);
  return std::move(output.bytes);
}

}

std::vector<uint8_t> writeProgram(Module &module, const std::vector<uint8_t> &runtime) {
  Runtime parsed(runtime);
  return Program(module, parsed).write();
}

}
