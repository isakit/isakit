//===- Env.h - Type checking environment ------------------------*- C++ -*-===//

#ifndef ASLKIT_SEMA_ENV_H
#define ASLKIT_SEMA_ENV_H

#include "aslkit/Sema/TypeInfo.h"
#include <string>
#include <unordered_map>
#include <vector>

namespace aslkit {

class Env {
public:
  // Types
  void addType(const std::string &name, TyInfo ty);
  TyInfo *lookupType(const std::string &name);

  // Global/local variables
  void addGlobal(const std::string &name, TyInfo ty);
  void addLocal(const std::string &name, TyInfo ty);
  TyInfo *lookupVar(const std::string &name);

  // Functions and accessors
  void addFunc(const std::string &name, FuncSig sig);
  FuncSig *lookupFunc(const std::string &name);
  std::vector<FuncSig *> lookupFuncAll(const std::string &name);

  // Enum values: maps "Fault_None" -> "Fault" (the enum type name)
  void addEnumValue(const std::string &value, const std::string &typeName);
  std::string *lookupEnumValue(const std::string &value);

  // Scope management
  void pushScope();
  void popScope();

  // Type info arena: all TyInfo objects live here
  TyInfo *alloc(TyInfo ty);

private:
  std::unordered_map<std::string, TyInfo> types;
  std::unordered_map<std::string, TyInfo> globals;
  std::vector<std::unordered_map<std::string, TyInfo>> localScopes;
  std::unordered_multimap<std::string, FuncSig> funcs;
  std::unordered_map<std::string, std::string> enumValues;
  std::vector<TyInfo> arena;
};

} // namespace aslkit

#endif // ASLKIT_SEMA_ENV_H
