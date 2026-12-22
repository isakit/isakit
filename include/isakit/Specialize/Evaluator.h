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

#include "isakit/Specialize/Value.h"

#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/IR/BuiltinOps.h"
#include "llvm/Support/raw_ostream.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace isakit::spec {

struct EvaluatorOptions {
  /// Whether reached facts are checked.
  bool checkFacts = true;
  /// The seed of a random choice of unspecified values, or none to make the
  /// choice of the reference interpreter.
  std::optional<uint64_t> seed;
  /// The number of operations executed before a resource error, which the
  /// specializer counts for each root.
  uint64_t maxSteps = 4'000'000'000;
  /// The number of active calls before a resource error.
  unsigned maxDepth = 100'000;
  /// The number of bits of an integer, bitvector, or rational part before a
  /// resource error.
  unsigned maxBits = 1u << 20;
  /// The length of an array before a resource error.
  uint64_t maxLength = 1u << 24;
  /// Whether the specializer leaves out a root it fails on, after reporting
  /// the failure, instead of failing.
  bool keepGoing = false;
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
  /// A call hook stopped the run.
  Stopped,
};

struct EvaluationResult {
  Outcome outcome;
  /// The result of main when it returned.
  int64_t status = 0;
};

/// The result of calling a function.
struct CallResult {
  /// Exit when the function returned or an exception left it.
  Outcome outcome = Outcome::Exit;
  llvm::SmallVector<RuntimeValue> results;
  /// The exception that left the function, if any.
  std::optional<RuntimeValue> exception;
  /// The code of the dynamic error, for the outcome DynamicError.
  std::string errorCode;
};

/// The intervals of values that the type of an integer allows, which is at a
/// path of an aggregate. An integer without bounds has none.
struct IntegerBounds {
  llvm::SmallVector<unsigned> path;
  llvm::SmallVector<std::pair<llvm::APInt, llvm::APInt>> intervals;
};

/// Replaces a call, or implements an isa.cut, when it returns results.
using CallHook = std::function<std::optional<llvm::SmallVector<RuntimeValue>>(
    llvm::StringRef callee, llvm::ArrayRef<RuntimeValue> args,
    mlir::Operation *call)>;

/// Observes an operation that states the range of an integer, with its
/// operands, before the evaluator checks the fact.
using FactHook = std::function<void(mlir::Operation *fact,
                                    llvm::ArrayRef<RuntimeValue> operands)>;

/// Observes a reference to a global.
using GlobalHook = std::function<void(mlir::StringAttr name)>;

/// An evaluator of one module that keeps its globals between calls.
class Machine {
public:
  Machine(mlir::ModuleOp module, const EvaluatorOptions &options,
          llvm::raw_ostream &out, llvm::raw_ostream &err);
  ~Machine();

  void setCallHook(CallHook hook);
  void setFactHook(FactHook hook);
  void setGlobalHook(GlobalHook hook);
  /// Returns the number of active calls, which tells apart the frames that a
  /// hook runs in.
  size_t depth() const;
  /// Makes the run stop with the outcome Stopped when the current call hook
  /// returns.
  void stop();
  /// Runs the global initializers in module order. The optional function
  /// may change the initial value of each global before the initializers
  /// that follow run.
  bool initialize(
      llvm::function_ref<void(mlir::StringAttr, RuntimeValue &)> settle = {});
  /// Returns the cell of a global, or null when there is none.
  Cell *getGlobal(mlir::StringAttr name);
  /// Calls a function with the current globals.
  CallResult call(mlir::func::FuncOp func, llvm::ArrayRef<RuntimeValue> args);
  /// Calls a function that returns unspecified values of isa.arbitrary, and
  /// gives the bounds of the integers of each result.
  CallResult call(mlir::func::FuncOp func, llvm::ArrayRef<RuntimeValue> args,
                  llvm::SmallVectorImpl<llvm::SmallVector<IntegerBounds>>
                      &bounds);
  /// Evaluates an operation free of memory effects on the given operands.
  bool evaluate(mlir::Operation &op, llvm::ArrayRef<RuntimeValue> operands,
                llvm::SmallVectorImpl<RuntimeValue> &results);
  /// Runs the global initializers and then main.
  EvaluationResult run();

  class Impl;

private:
  std::unique_ptr<Impl> impl;
};

/// Runs a module, writing what it prints to `out` and diagnostics to `err`.
EvaluationResult evaluate(mlir::ModuleOp module,
                          const EvaluatorOptions &options,
                          llvm::raw_ostream &out, llvm::raw_ostream &err);

} // namespace isakit::spec

#endif // ISAKIT_SPECIALIZE_EVALUATOR_H
