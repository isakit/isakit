//===- Env.cpp - Type checking environment --------------------------------===//

#include "aslkit/Sema/Env.h"

namespace aslkit {

void Env::addType(const std::string &name, TyInfo ty) { types[name] = ty; }

TyInfo *Env::lookupType(const std::string &name) {
  auto it = types.find(name);
  return it != types.end() ? &it->second : nullptr;
}

const TyInfo *Env::lookupType(const std::string &name) const {
  auto it = types.find(name);
  return it != types.end() ? &it->second : nullptr;
}

void Env::addSubtype(const std::string &child, const std::string &parent) {
  subtypeOf[child] = parent;
}

bool Env::isSubtypeOf(const std::string &child,
                      const std::string &parent) const {
  std::string cur = child;
  // Walk the chain with a depth limit to avoid cycles.
  for (int depth = 0; depth < 100; depth++) {
    auto it = subtypeOf.find(cur);
    if (it == subtypeOf.end())
      return false;
    if (it->second == parent)
      return true;
    cur = it->second;
  }
  return false;
}

std::optional<std::string>
Env::commonSupertype(const std::string &a, const std::string &b) const {
  // Collect all supertypes of a (including a itself), with cycle protection.
  std::unordered_set<std::string> aSupers;
  std::string cur = a;
  aSupers.insert(cur);
  for (int depth = 0; depth < 100; depth++) {
    auto it = subtypeOf.find(cur);
    if (it == subtypeOf.end())
      break;
    cur = it->second;
    if (aSupers.count(cur))
      break; // cycle
    aSupers.insert(cur);
  }

  // Walk up from b and find the first match.
  cur = b;
  if (aSupers.count(cur))
    return cur;
  for (int depth = 0; depth < 100; depth++) {
    auto it = subtypeOf.find(cur);
    if (it == subtypeOf.end())
      break;
    cur = it->second;
    if (aSupers.count(cur))
      return cur;
  }

  return std::nullopt;
}

void Env::addGlobal(const std::string &name, TyInfo ty) { globals[name] = ty; }

void Env::addLocal(const std::string &name, TyInfo ty) {
  if (!localScopes.empty())
    localScopes.back()[name] = ty;
}

TyInfo *Env::lookupVar(const std::string &name) {
  for (auto it = localScopes.rbegin(); it != localScopes.rend(); ++it) {
    auto found = it->find(name);
    if (found != it->end())
      return &found->second;
  }
  auto git = globals.find(name);
  return git != globals.end() ? &git->second : nullptr;
}

const TyInfo *Env::lookupVar(const std::string &name) const {
  for (auto it = localScopes.rbegin(); it != localScopes.rend(); ++it) {
    auto found = it->find(name);
    if (found != it->end())
      return &found->second;
  }
  auto git = globals.find(name);
  return git != globals.end() ? &git->second : nullptr;
}

void Env::addFunc(const std::string &name, FuncSig sig) {
  funcs.emplace(name, sig);
}

FuncSig *Env::lookupFunc(const std::string &name) {
  auto it = funcs.find(name);
  return it != funcs.end() ? &it->second : nullptr;
}

std::vector<FuncSig *> Env::lookupFuncAll(const std::string &name) {
  std::vector<FuncSig *> result;
  auto range = funcs.equal_range(name);
  for (auto it = range.first; it != range.second; ++it)
    result.push_back(&it->second);
  return result;
}

void Env::addEnumValue(const std::string &value, const std::string &typeName) {
  enumValues[value] = typeName;
}

std::string *Env::lookupEnumValue(const std::string &value) {
  auto it = enumValues.find(value);
  return it != enumValues.end() ? &it->second : nullptr;
}

void Env::addImmutableExpr(const std::string &name, const Expr *e) {
  if (!localImmutables.empty())
    localImmutables.back()[name] = e;
  else
    globalImmutables[name] = e;
}

const Expr *Env::lookupImmutableExpr(const std::string &name) const {
  for (auto it = localImmutables.rbegin(); it != localImmutables.rend(); ++it) {
    auto found = it->find(name);
    if (found != it->end())
      return found->second;
  }
  auto git = globalImmutables.find(name);
  return git != globalImmutables.end() ? git->second : nullptr;
}

void Env::pushScope() {
  localScopes.emplace_back();
  localImmutables.emplace_back();
}

void Env::popScope() {
  if (!localScopes.empty())
    localScopes.pop_back();
  if (!localImmutables.empty())
    localImmutables.pop_back();
}

TyInfo *Env::alloc(TyInfo ty) {
  arena.push_back(std::move(ty));
  return &arena.back();
}

} // namespace aslkit
