#include "IRGenInternals.h"

using namespace slkit;
using namespace slkit::ast;
using namespace mlir;

LogicalResult IRGen::convertAssign(const LExpr &lexpr, Value rhs,
                                   Location loc) {
  return std::visit(
      [&](const auto &le) -> LogicalResult {
        using T = std::decay_t<decltype(le)>;
        if constexpr (std::is_same_v<T, LEDiscard>) {
          // Discard: value evaluated for side effects, result unused.
          return success();
        } else if constexpr (std::is_same_v<T, LEVar>) {
          // Base case: write to root variable.
          auto ref = symbolTable.lookup(le.name);
          if (!ref)
            return emitError(loc) << "undefined variable '" << le.name << "'";
          // TODO: var.local.write %ref, %rhs
          return success();
        } else if constexpr (std::is_same_v<T, LESlice>) {
          // Read-modify-write: read base, splice in rhs, recurse.
          // TODO: convertLExprToValue(*le.lexpr) to get current value.
          // Apply comb.extract + comb.concat (static) or dyn.inject (dynamic).
          // Recurse: convertAssign(*le.lexpr, newVal, loc).
          return success();
        } else if constexpr (std::is_same_v<T, LESetField>) {
          // Read-modify-write with hw.struct_inject.
          // TODO: convertLExprToValue(*le.lexpr) to get current struct.
          // hw.struct_inject for the field.
          // Recurse: convertAssign(*le.lexpr, newStruct, loc).
          return success();
        } else if constexpr (std::is_same_v<T, LESetFields>) {
          // Read-modify-write with hw.struct_inject for multiple fields.
          // TODO: Similar to LESetField but for each field in le.fields.
          return success();
        } else if constexpr (std::is_same_v<T, LESetArray>) {
          // Read-modify-write with hw.array_inject.
          // TODO: convertLExprToValue(*le.lexpr) to get current array.
          // hw.array_inject at le.index.
          // Recurse: convertAssign(*le.lexpr, newArray, loc).
          return success();
        } else if constexpr (std::is_same_v<T, LESetEnumArray>) {
          // Same as LESetArray but with enum-to-integer index conversion.
          return success();
        } else if constexpr (std::is_same_v<T, LESetCollectionFields>) {
          // Global collection: var.global.read + hw.struct_inject +
          // var.global.write.
          // TODO: Read @le.name, inject fields, write back.
          return success();
        } else if constexpr (std::is_same_v<T, LEDestructuring>) {
          // Tuple destructuring: extract each element, assign to sub-lexprs.
          // TODO: hw.struct_extract for each non-discard sub-lexpr.
          return success();
        } else {
          return emitError(loc) << "unknown l-expression kind";
        }
      },
      lexpr.desc);
}

llvm::Expected<Value> IRGen::convertLExprToValue(const LExpr &lexpr,
                                                 Location loc) {
  return std::visit(
      [&](const auto &le) -> llvm::Expected<Value> {
        using T = std::decay_t<decltype(le)>;
        if constexpr (std::is_same_v<T, LEVar>) {
          auto ref = symbolTable.lookup(le.name);
          if (!ref)
            return llvm::make_error<llvm::StringError>(
                "undefined variable '" + le.name + "'",
                llvm::inconvertibleErrorCode());
          // TODO: var.local.read %ref
          return ref;
        } else if constexpr (std::is_same_v<T, LESetField>) {
          // TODO: convertLExprToValue(*le.lexpr) + hw.struct_extract
          return llvm::make_error<llvm::StringError>(
              "lexpr_to_value not yet implemented",
              llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, LESetArray>) {
          // TODO: convertLExprToValue(*le.lexpr) + hw.array_get
          return llvm::make_error<llvm::StringError>(
              "lexpr_to_value not yet implemented",
              llvm::inconvertibleErrorCode());
        } else if constexpr (std::is_same_v<T, LESlice>) {
          // TODO: convertLExprToValue(*le.lexpr) + comb.extract/dyn.extract
          return llvm::make_error<llvm::StringError>(
              "lexpr_to_value not yet implemented",
              llvm::inconvertibleErrorCode());
        } else {
          return llvm::make_error<llvm::StringError>(
              "cannot read l-expression", llvm::inconvertibleErrorCode());
        }
      },
      lexpr.desc);
}
