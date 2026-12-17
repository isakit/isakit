//===- Emitter.h - Lean backend ---------------------------------*- C++ -*-===//
//
// Emits a Lean 4 model from the static IR of isakit-spec, as specified in
// docs/Lean.md.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_LEAN_EMITTER_H
#define ISAKIT_LEAN_EMITTER_H

#include "mlir/IR/BuiltinOps.h"
#include "llvm/Support/raw_ostream.h"

#include <cstdint>
#include <string>

namespace isakit::lean {

struct EmitOptions {
  /// The namespace of the model.
  std::string ns = "Model";
  /// The number of checks against the static IR appended to the model.
  unsigned tests = 0;
  /// The seed of the inputs of the checks.
  uint64_t seed = 1;
};

/// Turns the control flow of the residual functions into structured control
/// flow for the emitter.
mlir::LogicalResult prepare(mlir::ModuleOp module);

/// Emits the model of a prepared module. The checks run the residual
/// functions of `original`, the module before preparation.
mlir::LogicalResult emit(mlir::ModuleOp prepared, mlir::ModuleOp original,
                         const EmitOptions &options, llvm::raw_ostream &os,
                         llvm::raw_ostream &err);

} // namespace isakit::lean

#endif // ISAKIT_LEAN_EMITTER_H
