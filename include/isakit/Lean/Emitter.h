//===- Emitter.h - Lean backend ---------------------------------*- C++ -*-===//
//
// Emits a Lean 4 model from the static IR of isakit-spec, as specified in
// docs/Lean.md.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_LEAN_EMITTER_H
#define ISAKIT_LEAN_EMITTER_H

#include "isakit/Model/Model.h"

#include "mlir/IR/BuiltinOps.h"
#include "llvm/ADT/APInt.h"
#include "llvm/Support/raw_ostream.h"

#include <cstdint>
#include <string>
#include <vector>

namespace isakit::lean {

/// An instruction of a program at its offset from the start of the program,
/// with the instruction window that holds it.
using Instruction = isakit::model::Instruction;

struct EmitOptions {
  /// The namespace of the model.
  std::string ns = "Model";
  /// The number of checks against the static IR appended to the model.
  unsigned tests = 0;
  /// The seed of the inputs of the checks.
  uint64_t seed = 1;
  /// The functions of a program that the model runs, which add its listing,
  /// the definitions that run it, and the lemmas that fetch and decode its
  /// instructions, with offsets from the first. Empty for a model without a
  /// program.
  std::vector<std::string> symbols;
  std::vector<Instruction> instructions;
  /// The Lean module that declares the state, whose namespace has the same
  /// name, or empty for a model that declares it.
  std::string state;
};

/// Emits the model of a module prepared with isakit::model::prepare. The
/// checks run the residual functions of `original`, the module before
/// preparation.
mlir::LogicalResult emit(mlir::ModuleOp prepared, mlir::ModuleOp original,
                         const EmitOptions &options, llvm::raw_ostream &os,
                         llvm::raw_ostream &err);

/// Emits the Lean module that declares the state of the isa.state of a module,
/// for the models whose options name it. The namespace is that of the options.
mlir::LogicalResult emitState(mlir::ModuleOp module, const EmitOptions &options,
                              llvm::raw_ostream &os, llvm::raw_ostream &err);

} // namespace isakit::lean

#endif // ISAKIT_LEAN_EMITTER_H
