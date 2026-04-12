#include "IRGenInternals.h"

using namespace slkit;
using namespace slkit::ast;
using namespace mlir;

// First pass: register types and globals

LogicalResult IRGen::registerDecls(const AST &ast) {
  for (const auto &decl : ast) {
    auto result = std::visit(
        [&](const auto &d) -> LogicalResult {
          using T = std::decay_t<decltype(d)>;
          if constexpr (std::is_same_v<T, TypeDecl>)
            return registerTypeDecl(d);
          else if constexpr (std::is_same_v<T, GlobalStorage>)
            return registerGlobal(d);
          else
            return success();
        },
        decl.desc);
    if (failed(result))
      return failure();
  }
  return success();
}

LogicalResult IRGen::registerTypeDecl(const TypeDecl &typeDecl) {
  // TODO: Convert typeDecl.ty and store in typeTable.
  // For enum types, populate enumTable with label lists.
  return success();
}

LogicalResult IRGen::registerGlobal(const GlobalStorage &global) {
  // TODO: Convert global type and store in globalTypes.
  return success();
}

// Type conversion

llvm::Expected<Type> IRGen::convertType(const Ty &ty) {
  return std::visit(
      [&](const auto &t) -> llvm::Expected<Type> {
        using T = std::decay_t<decltype(t)>;
        if constexpr (std::is_same_v<T, TBool>)
          return builder.getI1Type();
        else if constexpr (std::is_same_v<T, TInt>) {
          // TODO: Convert constraint kind to !ap.int or !ap.int<constraints>.
          return llvm::make_error<llvm::StringError>(
              "int type not yet implemented", llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, TBits>) {
          // TODO: Evaluate width expression. If constant -> iN.
          // If parameterized -> !dyn.bits.
          return llvm::make_error<llvm::StringError>(
              "bits type not yet implemented", llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, TReal>) {
          // TODO: Return !ap.real.
          return llvm::make_error<llvm::StringError>(
              "real type not yet implemented", llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, TString>) {
          return llvm::make_error<llvm::StringError>(
              "string type unsupported", llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, TEnum>) {
          // TODO: Compute width from label count, return iN.
          return llvm::make_error<llvm::StringError>(
              "enum type not yet implemented", llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, TTuple>) {
          // TODO: Convert each element type, return
          // !hw.struct<"0": T0, "1": T1, ...>.
          return llvm::make_error<llvm::StringError>(
              "tuple type not yet implemented", llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, TArray>) {
          // TODO: Convert element type and index, return !hw.array<N x T>.
          return llvm::make_error<llvm::StringError>(
              "array type not yet implemented", llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, TRecord>) {
          // TODO: Convert each field, return !hw.struct<fields...>.
          return llvm::make_error<llvm::StringError>(
              "record type not yet implemented", llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, TException>) {
          // TODO: Convert fields to !hw.struct<fields...>.
          return llvm::make_error<llvm::StringError>(
              "exception type not yet implemented",
              llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, TCollection>) {
          // TODO: Convert fields to !hw.struct<fields...>.
          return llvm::make_error<llvm::StringError>(
              "collection type not yet implemented",
              llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, TNamed>) {
          auto it = typeTable.find(t.name);
          if (it != typeTable.end())
            return it->second;
          return llvm::make_error<llvm::StringError>(
              "unknown type '" + t.name + "'", llvm::inconvertibleErrorCode());
        }
        return llvm::make_error<llvm::StringError>(
            "type conversion not yet implemented",
            llvm::inconvertibleErrorCode());
      },
      ty.desc);
}

Value IRGen::emitBaseValue(Type ty, Location loc) {
  // TODO: Emit the ASL base value for a given type:
  // - iN: arith.constant 0 : iN
  // - !ap.int: ap.constant 0
  // - !ap.real: ap.rconstant 0 / 1
  // - i1: arith.constant false
  // - !hw.struct: recursively emit base values for each field
  // - !hw.array: fill with base value of element type
  // - !dyn.bits: dyn.zeros %width
  return {};
}
