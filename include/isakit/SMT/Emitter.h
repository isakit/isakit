//===- Emitter.h - SMT backend ----------------------------------*- C++ -*-===//
//
// Emits an SMT-LIB relation from the static IR of isakit-spec, as specified
// in docs/ai/using/SMT.md.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SMT_EMITTER_H
#define ISAKIT_SMT_EMITTER_H

#include "isakit/Model/Model.h"

#include "mlir/IR/BuiltinOps.h"
#include "llvm/Support/raw_ostream.h"

#include <string>
#include <vector>

namespace isakit::smtlib {

struct EmitOptions {
  /// The root of a relation of one root. When it is empty, the relation is
  /// the step of every root with an encoding, unless the module has one root
  /// and the relation has one step and no program.
  std::string root;
  /// The number of steps of the step relation.
  unsigned steps = 1;
  /// Whether the environment is a flat memory of bytes, which the memory
  /// accesses among the cuts read and write.
  bool flatMemory = false;
  /// A prefix of every symbol that the relation declares or defines, so that
  /// the relations of several models share one solver context.
  std::string prefix;
  /// The functions of a program whose instructions the steps fetch at the
  /// PC, with offsets from the first. Empty for a relation without a
  /// program.
  std::vector<std::string> symbols;
  std::vector<isakit::model::Instruction> instructions;
};

/// Emits the relation of a module of static IR. The module is prepared and
/// converted in place.
mlir::LogicalResult emit(mlir::ModuleOp module, const EmitOptions &options,
                         llvm::raw_ostream &os, llvm::raw_ostream &err);

} // namespace isakit::smtlib

#endif // ISAKIT_SMT_EMITTER_H
