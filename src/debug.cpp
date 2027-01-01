#include "debug.hpp"

#include <filesystem>

#include <llvm/BinaryFormat/Dwarf.h>

namespace trust {

namespace dwarf = llvm::dwarf;

DebugInfo::DebugInfo(llvm::Module &module, const std::vector<SourceFile> &sources, LowerType lower,
                     FindFields findFields,
                     FindTag findTag)
    : module(module), lower(std::move(lower)), findFields(std::move(findFields)), findTag(std::move(findTag)), builder(module) {
  module.addModuleFlag(llvm::Module::Warning, "Debug Info Version", llvm::DEBUG_METADATA_VERSION);
  module.addModuleFlag(llvm::Module::Warning, "Dwarf Version", 4);
  for (const SourceFile &source : sources) {
    std::filesystem::path path = source.path;
    if (source.path[0] != '<') {
      path = std::filesystem::absolute(path).lexically_normal();
    }
    files.push_back(builder.createFile(path.filename().string(), path.parent_path().string()));
  }
  unit = builder.createCompileUnit(llvm::DISourceLanguageName(dwarf::DW_LANG_C_plus_plus), files[0], "trust", false,
                                   "", 0);
}

void DebugInfo::openFunction(llvm::Function *lowered, const std::string &name, Span span) {
  llvm::DISubroutineType *type = builder.createSubroutineType(builder.getOrCreateTypeArray({}));
  unsigned line = static_cast<unsigned>(span.line);
  current.function = builder.createFunction(files[span.file], name, lowered->getName(), files[span.file], line, type, line,
                                    llvm::DINode::FlagPrototyped,
                                    llvm::DISubprogram::SPFlagDefinition | llvm::DISubprogram::SPFlagLocalToUnit);
  current.file = span.file;
  current.scopes.clear();
  lowered->setSubprogram(current.function);
}

void DebugInfo::closeFunction() {
  current.function = nullptr;
}

bool DebugInfo::isOpen() const {
  return current.function != nullptr;
}

DebugPlace DebugInfo::pause() {
  return std::exchange(current, {});
}

void DebugInfo::resume(DebugPlace place) {
  current = std::move(place);
}

size_t DebugInfo::fileOf(const llvm::DILocation &place) const {
  const llvm::DIFile *file = place.getFile();
  for (size_t index = 0; index < files.size(); index++) {
    if (files[index] == file) {
      return index;
    }
  }
  return 0;
}

llvm::DIScope *DebugInfo::scopeOf(size_t file) {
  if (file == current.file) {
    return current.function;
  }
  auto known = current.scopes.find(file);
  if (known == current.scopes.end()) {
    known = current.scopes.emplace(file, builder.createLexicalBlockFile(current.function, files[file])).first;
  }
  return known->second;
}

llvm::DebugLoc DebugInfo::locate(Span span) {
  if (current.function == nullptr) {
    return {};
  }
  return llvm::DILocation::get(module.getContext(), static_cast<unsigned>(span.line),
                               static_cast<unsigned>(span.column), scopeOf(span.file));
}

void DebugInfo::declareVariable(llvm::IRBuilder<> &code, llvm::Value *address, const Variable &variable,
                                bool isReference, size_t parameter) {
  if (current.function == nullptr || variable.type == Type::Void || variable.name[0] == '%') {
    return;
  }
  Span span = variable.span;
  if (!variable.isDeclared) {
    span.file = current.file;
  }
  llvm::DIScope *scope = scopeOf(span.file);
  unsigned line = static_cast<unsigned>(span.line);
  llvm::DIType *type = describe(variable.type);
  llvm::DILocalVariable *described = nullptr;
  if (parameter > 0) {
    described = builder.createParameterVariable(scope, variable.name, static_cast<unsigned>(parameter),
                                                files[span.file], line, type, true);
  } else {
    described = builder.createAutoVariable(scope, variable.name, files[span.file], line, type, true);
  }
  llvm::DIExpression *expression = builder.createExpression();
  if (isReference) {
    expression = builder.createExpression({dwarf::DW_OP_deref, dwarf::DW_OP_plus_uconst, 8});
  }
  builder.insertDeclare(address, described, expression, locate(span).get(), code.GetInsertBlock());
}

void DebugInfo::declareGlobal(llvm::GlobalVariable *global, const Variable &variable) {
  if (!variable.isDeclared || variable.type == Type::Void) {
    return;
  }
  global->addDebugInfo(builder.createGlobalVariableExpression(
      unit, variable.name, "", files[variable.span.file], static_cast<unsigned>(variable.span.line),
      describe(variable.type), true));
}

void DebugInfo::finish() {
  builder.finalize();
}

llvm::DIType *DebugInfo::createPointer(llvm::DIType *target) {
  return builder.createPointerType(target, module.getDataLayout().getPointerSizeInBits());
}

llvm::DIType *DebugInfo::createStruct(const std::string &name, uint64_t size, const std::vector<StoredField> &fields) {
  llvm::DICompositeType *result = builder.createStructType(unit, name, files[0], 0, size * 8, 64,
                                                           llvm::DINode::FlagZero, nullptr, llvm::DINodeArray());
  std::vector<llvm::Metadata *> members;
  for (const StoredField &field : fields) {
    llvm::DIType *type = describe(field.type);
    members.push_back(builder.createMemberType(result, field.name, files[0], 0, type->getSizeInBits(), 0,
                                               field.offset * 8, llvm::DINode::FlagZero, type));
  }
  builder.replaceArrays(result, builder.getOrCreateArray(members));
  return result;
}

llvm::DIType *DebugInfo::describeSequence(Type type) {
  llvm::DIType *element = nullptr;
  if (type == Type::String) {
    element = builder.createBasicType("char", 8, dwarf::DW_ATE_signed_char);
  } else if (*type.element == Type::Void) {
    element = builder.createUnspecifiedType("void");
  } else {
    element = describe(*type.element);
  }
  llvm::DIType *length = describe(Type::Number64);
  llvm::DIType *data = createPointer(element);
  std::string name = typeName(type);
  uint64_t size = 128;
  if (type.kind == TypeKind::Array) {
    size = 256;
  }
  llvm::DICompositeType *result = builder.createStructType(unit, name, files[0], 0, size, 64, llvm::DINode::FlagZero,
                                                           nullptr, llvm::DINodeArray());
  std::vector<llvm::Metadata *> members = {
      builder.createMemberType(result, "data", files[0], 0, data->getSizeInBits(), 0, 0, llvm::DINode::FlagZero, data),
      builder.createMemberType(result, "length", files[0], 0, 64, 0, 64, llvm::DINode::FlagZero, length),
  };
  builder.replaceArrays(result, builder.getOrCreateArray(members));
  if (type.kind == TypeKind::Array) {
    return createPointer(result);
  }
  return result;
}

llvm::DIType *DebugInfo::describeObject(Type type) {
  const std::string name = typeName(type);
  llvm::DIType *placeholder = builder.createReplaceableCompositeType(dwarf::DW_TAG_structure_type, name, unit, files[0], 0);
  llvm::DIType *pointer = createPointer(placeholder);
  types[name] = pointer;
  std::vector<StoredField> fields = findFields(type);
  uint64_t size = 0;
  for (const StoredField &field : fields) {
    size = std::max(size, field.offset + module.getDataLayout().getTypeAllocSize(lower(field.type)).getFixedValue());
  }
  llvm::DIType *described = createStruct(name, size, fields);
  builder.replaceTemporary(llvm::TempDIType(placeholder), described);
  return pointer;
}

llvm::DIType *DebugInfo::describeTuple(Type type) {
  auto *lowered = llvm::cast<llvm::StructType>(lower(type));
  const llvm::StructLayout *layout = module.getDataLayout().getStructLayout(lowered);
  std::vector<StoredField> fields;
  for (size_t index = 0; index < type.alternatives->members.size(); index++) {
    fields.push_back({"_" + std::to_string(index), type.alternatives->members[index],
                      layout->getElementOffset(static_cast<unsigned>(index)).getFixedValue()});
  }
  return createStruct(typeName(type), layout->getSizeInBytes().getFixedValue(), fields);
}

llvm::DIType *DebugInfo::describeUnion(Type type, uint64_t size) {
  std::vector<StoredField> fields = {{"tag", Type::Number64, 0}};
  for (Type member : alternativesOf(type)) {
    if (member.kind == TypeKind::Literal) {
      member = member.literal->base;
    }
    if (!isNullish(member) && fields.back().type != member) {
      fields.push_back({"as" + std::to_string(findTag(member)), member, 8});
    }
  }
  return createStruct(typeName(type), size, fields);
}

llvm::DIType *DebugInfo::describe(Type type) {
  std::string name = typeName(type);
  auto known = types.find(name);
  if (known != types.end()) {
    return known->second;
  }
  llvm::Type *lowered = lower(type);
  uint64_t size = module.getDataLayout().getTypeAllocSizeInBits(lowered).getFixedValue();
  llvm::DIType *result = nullptr;
  if (type == Type::String || type.kind == TypeKind::Slice || type.kind == TypeKind::Array) {
    result = describeSequence(type);
  } else if (type.kind == TypeKind::Object && lowered->isPointerTy()) {
    return describeObject(type);
  } else if (type.kind == TypeKind::Tuple) {
    result = describeTuple(type);
  } else if (type.kind == TypeKind::FixedArray) {
    llvm::Metadata *range = builder.getOrCreateSubrange(0, static_cast<int64_t>(type.length));
    result = builder.createArrayType(size, 64, describe(*type.element), builder.getOrCreateArray({range}));
  } else if (lowered->isDoubleTy() || lowered->isFloatTy()) {
    result = builder.createBasicType(name, size, dwarf::DW_ATE_float);
  } else if (type == Type::Boolean) {
    result = builder.createBasicType(name, 8, dwarf::DW_ATE_boolean);
  } else if (lowered->isIntegerTy()) {
    unsigned encoding = dwarf::DW_ATE_signed;
    if (isInteger(type) && !isSigned(type)) {
      encoding = dwarf::DW_ATE_unsigned;
    }
    result = builder.createBasicType(name, size, encoding);
  } else if (lowered->isPointerTy()) {
    result = createPointer(nullptr);
    std::optional<Type> present;
    if (type.kind == TypeKind::Union) {
      present = withoutNullish(type);
    }
    if (present && present->kind != TypeKind::Union && lower(*present)->isPointerTy()) {
      result = describe(*present);
    }
  } else if (lowered == lower(Type::String)) {
    result = describe(Type::String);
  } else if (type.kind == TypeKind::Union) {
    result = describeUnion(type, size / 8);
  } else {
    result = createStruct(name, size / 8, {});
  }
  types[name] = result;
  return result;
}

}
