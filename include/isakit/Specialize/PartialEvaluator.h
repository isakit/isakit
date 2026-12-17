//===- PartialEvaluator.h - Specialization to static IR ---------*- C++ -*-===//
//
// Turns the roots of a configuration into functions of the static IR, as
// docs/PartialEvaluation.md describes, and compares them with interpreter
// mode on random inputs.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SPECIALIZE_PARTIALEVALUATOR_H
#define ISAKIT_SPECIALIZE_PARTIALEVALUATOR_H

#include "isakit/Specialize/Config.h"
#include "isakit/Specialize/Evaluator.h"

#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/OwningOpRef.h"

namespace isakit::spec {

/// Makes every function other than the roots and the cuts private, removes
/// the functions the roots and the global initializers do not reach, and
/// promotes the remaining locals to SSA values.
mlir::LogicalResult prepareModule(mlir::ModuleOp module, const Config &config);

/// Specializes every root of a configuration into a module of static IR, or
/// reports errors to `err` and returns null.
mlir::OwningOpRef<mlir::ModuleOp> specialize(mlir::ModuleOp module,
                                             const Config &config,
                                             const EvaluatorOptions &options,
                                             llvm::raw_ostream &err);

/// Simplifies a module of static IR with the canonicalizer and CSE.
mlir::LogicalResult simplify(mlir::ModuleOp module);

/// Runs each specialized root and the dynamic IR of the root on the same
/// random inputs and reports every difference to `err`.
mlir::LogicalResult checkSpecialization(mlir::ModuleOp dynamic,
                                        mlir::ModuleOp residual,
                                        const Config &config, unsigned trials,
                                        uint64_t seed, llvm::raw_ostream &err);

} // namespace isakit::spec

#endif // ISAKIT_SPECIALIZE_PARTIALEVALUATOR_H
