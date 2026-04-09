//===- Types.cpp - ASL type conversion ---------------------------*- C++
//-*-===//
//
// Converts ASL AST types to MLIR types in the ASL dialect.
//
//===----------------------------------------------------------------------===//

#include "IRGenInternals.h"

using namespace aslkit;
using namespace aslkit::ast;
using namespace mlir;

/// Check if two field lists have the same fields regardless of order.
static bool fieldsMatchUnordered(ArrayRef<asl::FieldInfo> a,
                                 ArrayRef<asl::FieldInfo> b) {
  if (a.size() != b.size())
    return false;
  for (const auto &fi : a) {
    bool found = false;
    for (const auto &ei : b) {
      if (ei.name == fi.name && ei.type == fi.type) {
        found = true;
        break;
      }
    }
    if (!found)
      return false;
  }
  return true;
}


std::optional<SmallVector<asl::FieldInfo>>
Context::convertFields(const std::vector<Field> &fields,
                       const ParamBindings &params) {
  SmallVector<asl::FieldInfo> result;
  result.reserve(fields.size());
  for (const auto &[name, ty] : fields) {
    auto mlirTy = convertType(*ty, params);
    if (!mlirTy)
      return std::nullopt;
    result.push_back({StringAttr::get(mlirCtx, name), mlirTy});
  }
  return result;
}

Type Context::convertType(const Ty &ty, const ParamBindings &params) {
  Location loc = this->loc(ty.posStart);
  if (std::holds_alternative<TInt>(ty.desc))
    return asl::IntType::get(mlirCtx);
  if (std::holds_alternative<TBool>(ty.desc))
    return IntegerType::get(mlirCtx, 1);
  if (std::holds_alternative<TReal>(ty.desc))
    return asl::RealType::get(mlirCtx);
  if (std::holds_alternative<TString>(ty.desc))
    return asl::StringType::get(mlirCtx);

  if (const auto *bits = std::get_if<TBits>(&ty.desc)) {
    auto width = evalConstUInt(*bits->width, params);
    if (!width)
      return asl::DynBitsType::get(mlirCtx);
    return IntegerType::get(mlirCtx, *width);
  }

  if (const auto *named = std::get_if<TNamed>(&ty.desc)) {
    // Check if already resolved.
    auto cached = typeTable.find(named->name);
    if (cached != typeTable.end())
      return cached->second;
    // Look up the TypeDecl and convert its underlying type.
    auto declIt = typeDeclTable.find(named->name);
    if (declIt == typeDeclTable.end()) {
      emitError(loc) << "unknown type name '" << named->name << "'";
      return {};
    }
    const TypeDecl *td = declIt->second;
    // Handle enums specially: the name comes from the TypeDecl.
    if (const auto *e = std::get_if<TEnum>(&td->ty->desc)) {
      llvm::SmallVector<std::string> labels(e->labels.begin(), e->labels.end());
      enumLabels[td->name] = std::move(labels);
      auto result = asl::EnumType::get(mlirCtx, td->name);
      typeTable[td->name] = result;
      return result;
    }
    // Handle records: the name comes from the TypeDecl.
    if (const auto *rec = std::get_if<TRecord>(&td->ty->desc)) {
      auto fields = convertFields(rec->fields, params);
      if (!fields)
        return {};
      auto result = asl::RecordType::get(mlirCtx, td->name, *fields);
      typeTable[td->name] = result;
      return result;
    }
    // Handle exceptions: same pattern as records.
    if (const auto *exc = std::get_if<TException>(&td->ty->desc)) {
      auto fields = convertFields(exc->fields, params);
      if (!fields)
        return {};
      auto result = asl::ExceptionType::get(mlirCtx, td->name, *fields);
      typeTable[td->name] = result;
      return result;
    }
    // Handle collections: desugared to records.
    if (const auto *col = std::get_if<TCollection>(&td->ty->desc)) {
      auto fields = convertFields(col->fields, params);
      if (!fields)
        return {};
      auto result = asl::RecordType::get(mlirCtx, td->name, *fields);
      typeTable[td->name] = result;
      return result;
    }
    // Recurse to resolve the underlying type (handles TNamed chains).
    auto result = convertType(*td->ty, params);
    if (result)
      typeTable[td->name] = result;
    return result;
  }

  if (const auto *e = std::get_if<TEnum>(&ty.desc)) {
    // aslref may inline type definitions in the serialized AST. Check if an
    // enum with the same labels was already registered under a proper name.
    for (const auto &[existingName, existingLabels] : enumLabels) {
      if (existingLabels.size() == e->labels.size() &&
          std::equal(existingLabels.begin(), existingLabels.end(),
                     e->labels.begin()))
        return typeTable[existingName];
    }
    std::string name = "__enum_" + std::to_string(anonTypeCounter++);
    llvm::SmallVector<std::string> labels(e->labels.begin(), e->labels.end());
    enumLabels[name] = std::move(labels);
    auto result = asl::EnumType::get(mlirCtx, name);
    typeTable[name] = result;
    return result;
  }

  if (const auto *rec = std::get_if<TRecord>(&ty.desc)) {
    auto fields = convertFields(rec->fields, params);
    if (!fields)
      return {};
    // Check if a named record with the same fields already exists.
    // aslref may reorder fields when inlining, so compare as sets.
    for (const auto &[name, type] : typeTable) {
      if (auto recTy = mlir::dyn_cast<asl::RecordType>(type))
        if (fieldsMatchUnordered(recTy.getFields(), *fields))
          return recTy;
    }
    std::string name = "__record_" + std::to_string(anonTypeCounter++);
    return asl::RecordType::get(mlirCtx, name, *fields);
  }
  if (const auto *exc = std::get_if<TException>(&ty.desc)) {
    auto fields = convertFields(exc->fields, params);
    if (!fields)
      return {};
    // Check if a named exception with the same fields already exists.
    for (const auto &[name, type] : typeTable) {
      if (auto excTy = mlir::dyn_cast<asl::ExceptionType>(type))
        if (fieldsMatchUnordered(excTy.getFields(), *fields))
          return excTy;
    }
    std::string name = "__exception_" + std::to_string(anonTypeCounter++);
    return asl::ExceptionType::get(mlirCtx, name, *fields);
  }

  if (const auto *tup = std::get_if<TTuple>(&ty.desc)) {
    SmallVector<Type> elts;
    for (const auto &t : tup->types) {
      auto ct = convertType(*t, params);
      if (!ct)
        return {};
      elts.push_back(ct);
    }
    return asl::TupleType::get(mlirCtx, elts);
  }

  if (const auto *arr = std::get_if<TArray>(&ty.desc)) {
    auto elemTy = convertType(*arr->elementType, params);
    if (!elemTy)
      return {};
    if (const auto *lenExpr = std::get_if<ArrayLengthExpr>(&arr->index)) {
      auto len = evalConstUInt(*lenExpr->length, params);
      if (!len) {
        emitError(loc) << "non-constant array length";
        return {};
      }
      return asl::ArrayType::get(mlirCtx, static_cast<uint64_t>(*len), elemTy);
    }
    if (const auto *lenEnum = std::get_if<ArrayLengthEnum>(&arr->index)) {
      return asl::EnumArrayType::get(mlirCtx, lenEnum->name, elemTy);
    }
    return {};
  }

  if (const auto *col = std::get_if<TCollection>(&ty.desc)) {
    auto fields = convertFields(col->fields, params);
    if (!fields)
      return {};
    std::string name = "__collection_" + std::to_string(anonTypeCounter++);
    return asl::RecordType::get(mlirCtx, name, *fields);
  }

  emitError(loc) << "unsupported ASL type";
  return {};
}
