#pragma once

#include "ast.hpp"

#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include <llvm/IR/DIBuilder.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Module.h>

namespace trust {

struct StoredField {
  std::string name;
  Type type;
  uint64_t offset = 0;
};

using FindFields = std::function<std::vector<StoredField>(Type)>;
using LowerType = std::function<llvm::Type *(Type)>;
using FindTag = std::function<uint64_t(Type)>;

struct DebugPlace {
  llvm::DISubprogram *function = nullptr;
  size_t file = 0;
  std::map<size_t, llvm::DIScope *> scopes;
};

class DebugInfo {
public:
  DebugInfo(llvm::Module &module, const std::vector<SourceFile> &sources, LowerType lower, FindFields findFields,
            FindTag findTag);

  void openFunction(llvm::Function *function, const std::string &name, Span span);
  void closeFunction();
  bool isOpen() const;
  DebugPlace pause();
  void resume(DebugPlace place);
  size_t fileOf(const llvm::DILocation &place) const;
  llvm::DebugLoc locate(Span span);
  void declareVariable(llvm::IRBuilder<> &builder, llvm::Value *address, const Variable &variable, bool isReference,
                       size_t parameter);
  void declareGlobal(llvm::GlobalVariable *global, const Variable &variable);
  void finish();

private:
  llvm::Module &module;
  LowerType lower;
  FindFields findFields;
  FindTag findTag;
  llvm::DIBuilder builder;
  llvm::DICompileUnit *unit = nullptr;
  std::vector<llvm::DIFile *> files;
  DebugPlace current;
  std::map<std::string, llvm::DIType *> types;

  llvm::DIScope *scopeOf(size_t file);
  llvm::DIType *describe(Type type);
  llvm::DIType *createStruct(const std::string &name, uint64_t size, const std::vector<StoredField> &fields);
  llvm::DIType *createPointer(llvm::DIType *target);
  llvm::DIType *describeSequence(Type type);
  llvm::DIType *describeObject(Type type);
  llvm::DIType *describeTuple(Type type);
  llvm::DIType *describeUnion(Type type, uint64_t size);
};

}
