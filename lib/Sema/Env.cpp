//===- Env.cpp - Type checking environment --------------------------------===//

#include "aslkit/Sema/Env.h"

namespace aslkit {

void Env::addType(const std::string &name, TyInfo ty) { types[name] = ty; }

TyInfo *Env::lookupType(const std::string &name) {
  auto it = types.find(name);
  return it != types.end() ? &it->second : nullptr;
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

void Env::addFunc(const std::string &name, FuncSig sig) {
  // Remove existing entries with same name and param count (override)
  auto range = funcs.equal_range(name);
  for (auto it = range.first; it != range.second;) {
    if (it->second.typeParamNames.size() == sig.typeParamNames.size() &&
        it->second.args.size() == sig.args.size()) {
      it = funcs.erase(it);
    } else {
      ++it;
    }
  }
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

void Env::pushScope() { localScopes.emplace_back(); }

void Env::popScope() {
  if (!localScopes.empty())
    localScopes.pop_back();
}

TyInfo *Env::alloc(TyInfo ty) {
  arena.push_back(ty);
  return &arena.back();
}

} // namespace aslkit
