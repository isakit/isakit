//===- Types.cpp - ASL type conversion ---------------------------*- C++ -*-===//
//
// Converts ASL AST types to MLIR types in the ASL dialect.
//
//===----------------------------------------------------------------------===//

#include "IRGenInternals.h"

using namespace aslkit;
using namespace aslkit::ast;
using namespace mlir;

std::optional<unsigned> Context::evalConstUInt(const Expr &expr,
                                               const ParamBindings &params) {
  if (const auto *lit = std::get_if<ELiteral>(&expr.desc))
    if (const auto *i = std::get_if<LitInt>(&lit->value)) {
      unsigned val;
      if (!llvm::StringRef(i->value).getAsInteger(10, val))
        return val;
    }
  // Handle parameterized variables (e.g. N in bits(N)).
  if (const auto *var = std::get_if<EVar>(&expr.desc)) {
    auto it = params.find(var->name);
    if (it != params.end())
      return static_cast<unsigned>(it->second);
  }
  return std::nullopt;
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
    if (!width) {
      emitError(unknownLoc) << "non-constant bitvector width";
      return {};
    }
    return asl::BitsType::get(mlirCtx, *width);
  }

  if (const auto *named = std::get_if<TNamed>(&ty.desc)) {
    // Check if already resolved.
    auto cached = typeTable.find(named->name);
    if (cached != typeTable.end())
      return cached->second;
    // Look up the TypeDecl and convert its underlying type.
    auto declIt = typeDeclTable.find(named->name);
    if (declIt == typeDeclTable.end()) {
      emitError(unknownLoc) << "unknown type name '" << named->name << "'";
      return {};
    }
    const TypeDecl *td = declIt->second;
    // Handle enums specially: the name comes from the TypeDecl.
    if (const auto *e = std::get_if<TEnum>(&td->ty->desc)) {
      llvm::SmallVector<std::string> labels(e->labels.begin(),
                                            e->labels.end());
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

  if (std::holds_alternative<TEnum>(ty.desc)) {
    emitError(unknownLoc) << "bare TEnum without enclosing TypeDecl";
    return {};
  }

  if (std::holds_alternative<TRecord>(ty.desc)) {
    emitError(unknownLoc) << "bare TRecord without enclosing TypeDecl";
    return {};
  }
  if (std::holds_alternative<TException>(ty.desc)) {
    emitError(unknownLoc) << "bare TException without enclosing TypeDecl";
    return {};
  }

  if (const auto *tup = std::get_if<TTuple>(&ty.desc)) {
    SmallVector<Type> elts;
    for (const auto &t : tup->types) {
      auto ct = convertType(*t, params);
      if (!ct)
        return {};
      elts.push_back(ct);
    }
    return TupleType::get(mlirCtx, elts);
  }

  if (const auto *arr = std::get_if<TArray>(&ty.desc)) {
    auto elemTy = convertType(*arr->elementType, params);
    if (!elemTy)
      return {};
    if (const auto *lenExpr = std::get_if<ArrayLengthExpr>(&arr->index)) {
      auto len = evalConstUInt(*lenExpr->length, params);
      if (!len) {
        emitError(unknownLoc) << "non-constant array length";
        return {};
      }
      return asl::ArrayType::get(mlirCtx, static_cast<uint64_t>(*len), elemTy);
    }
    if (const auto *lenEnum = std::get_if<ArrayLengthEnum>(&arr->index)) {
      return asl::EnumArrayType::get(mlirCtx, lenEnum->name, elemTy);
    }
    return {};
  }

  // TCollection is desugared to record.
  if (std::holds_alternative<TCollection>(ty.desc)) {
    emitError(unknownLoc) << "bare TCollection without enclosing TypeDecl";
    return {};
  }

  emitError(unknownLoc) << "unsupported ASL type";
  return {};
}
