//===- Evaluator.h - Interpreter mode of the specializer --------*- C++ -*-===//
//
// Runs a module of the dynamic IR with every value static: the global
// initializers in module order, then main. The evaluator follows the
// semantics of docs/Dialects.md, checks the facts it reaches, and reports
// dynamic errors as the reference interpreter classifies them.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SPECIALIZE_EVALUATOR_H
#define ISAKIT_SPECIALIZE_EVALUATOR_H

#include "mlir/IR/BuiltinOps.h"
#include "llvm/Support/raw_ostream.h"

#include <cstdint>
#include <optional>

namespace isakit::spec {

struct EvaluatorOptions {
  /// Whether reached facts are checked.
  bool checkFacts = true;
  /// The seed of a random choice of unspecified values, or none to make the
  /// choice of the reference interpreter.
  std::optional<uint64_t> seed;
  /// The number of operations executed before a resource error.
  uint64_t maxSteps = 4'000'000'000;
  /// The number of active calls before a resource error.
  unsigned maxDepth = 100'000;
  /// The number of bits of an integer, bitvector, or rational part before a
  /// resource error.
  unsigned maxBits = 1u << 20;
  /// The length of an array before a resource error.
  uint64_t maxLength = 1u << 24;
  /// The number of bits the elements of an array may allocate before a
  /// resource error.
  uint64_t maxArrayBits = uint64_t(1) << 33;
};

enum class Outcome {
  /// main returned.
  Exit,
  /// The program raised a dynamic error.
  DynamicError,
  /// The module violated the semantics of the IR, which indicates a bug in
  /// the importer, a pass, or the evaluator.
  InternalError,
  /// A resource limit of the evaluator was reached.
  ResourceError,
};

struct EvaluationResult {
  Outcome outcome;
  /// The result of main when it returned.
  int64_t status = 0;
};

/// Runs a module, writing what it prints to `out` and diagnostics to `err`.
EvaluationResult evaluate(mlir::ModuleOp module,
                          const EvaluatorOptions &options,
                          llvm::raw_ostream &out, llvm::raw_ostream &err);

} // namespace isakit::spec

#endif // ISAKIT_SPECIALIZE_EVALUATOR_H
