//===- Emitter.h - C backend ------------------------------------*- C++ -*-===//
//
// Emits C from the static IR of isakit-spec, as specified in docs/C.md.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_C_EMITTER_H
#define ISAKIT_C_EMITTER_H

#include "mlir/IR/BuiltinOps.h"
#include "llvm/Support/raw_ostream.h"

#include <cstdint>
#include <string>
#include <vector>

namespace isakit::c {

struct EmitOptions {
  /// The name under which the source and the checks include the header.
  std::string header = "model.h";
  /// Whether the source holds the text of the header in place of including
  /// it, which makes the model a single file. Such a model has one part and
  /// no checks.
  bool inlineHeader = false;
  /// The number of files that hold the roots. With more than one, the first
  /// file defines step and the others the roots, which lets the files
  /// compile in parallel.
  unsigned parts = 1;
  /// The number of checks against the static IR.
  unsigned checks = 0;
  /// The seed of the inputs of the checks.
  uint64_t seed = 1;
};

/// The files of a C model.
struct Files {
  std::string header;
  /// The source files, the first of which defines step.
  std::vector<std::string> sources;
  /// A program that runs the checks, empty without checks.
  std::string checks;
};

/// Emits the C model of a module of static IR.
mlir::LogicalResult emit(mlir::ModuleOp module, const EmitOptions &options,
                         Files &files, llvm::raw_ostream &err);

} // namespace isakit::c

#endif // ISAKIT_C_EMITTER_H
