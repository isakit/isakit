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

/// Emits the model of a module prepared with isakit::model::prepare. The
/// checks run the residual functions of `original`, the module before
/// preparation.
mlir::LogicalResult emit(mlir::ModuleOp prepared, mlir::ModuleOp original,
                         const EmitOptions &options, llvm::raw_ostream &os,
                         llvm::raw_ostream &err);

} // namespace isakit::lean

#endif // ISAKIT_LEAN_EMITTER_H
