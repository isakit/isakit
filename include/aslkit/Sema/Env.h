//===- Env.h - Type checking environment ------------------------*- C++ -*-===//

#ifndef ASLKIT_SEMA_ENV_H
#define ASLKIT_SEMA_ENV_H

#include "aslkit/Sema/TypeInfo.h"
#include <list>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace aslkit {

struct Expr; // forward declaration

class Env {
public:
  // Types
  void addType(const std::string &name, TyInfo ty);
  TyInfo *lookupType(const std::string &name);
  const TyInfo *lookupType(const std::string &name) const;

  // Subtype hierarchy
  void addSubtype(const std::string &child, const std::string &parent);
  bool isSubtypeOf(const std::string &child, const std::string &parent) const;
  std::optional<std::string> commonSupertype(const std::string &a,
                                             const std::string &b) const;

  // Global/local variables
  void addGlobal(const std::string &name, TyInfo ty);
  void addLocal(const std::string &name, TyInfo ty);
  TyInfo *lookupVar(const std::string &name);
  const TyInfo *lookupVar(const std::string &name) const;

  // Functions and accessors
  void addFunc(const std::string &name, FuncSig sig);
  FuncSig *lookupFunc(const std::string &name);
  std::vector<FuncSig *> lookupFuncAll(const std::string &name);

  // Enum values: maps "Fault_None" -> "Fault" (the enum type name)
  void addEnumValue(const std::string &value, const std::string &typeName);
  std::string *lookupEnumValue(const std::string &value);

  // Immutable expression bindings (let/constant values).
  // Stores non-owning pointers to AST expressions. The AST must outlive Env.
  void addImmutableExpr(const std::string &name, const Expr *e);
  const Expr *lookupImmutableExpr(const std::string &name) const;

  // Scope management
  void pushScope();
  void popScope();

  // Type info arena: all TyInfo objects live here
  TyInfo *alloc(TyInfo ty);

private:
  std::unordered_map<std::string, TyInfo> types;
  std::unordered_map<std::string, std::string> subtypeOf; // child -> parent
  std::unordered_map<std::string, TyInfo> globals;
  std::vector<std::unordered_map<std::string, TyInfo>> localScopes;
  std::unordered_multimap<std::string, FuncSig> funcs;
  std::unordered_map<std::string, std::string> enumValues;
  std::unordered_map<std::string, const Expr *> globalImmutables;
  std::vector<std::unordered_map<std::string, const Expr *>> localImmutables;
  std::list<TyInfo> arena;
};

} // namespace aslkit

#endif // ASLKIT_SEMA_ENV_H
