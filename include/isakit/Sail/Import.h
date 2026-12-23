//===- Import.h - Import of typed Sail ASTs into MLIR -----------*- C++ -*-===//
//
// Imports a typed Sail program into the dynamic IR described in
// docs/Dialects.md, as docs/Sail.md describes.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SAIL_IMPORT_H
#define ISAKIT_SAIL_IMPORT_H

#include "isakit/Sail/AST.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/OwningOpRef.h"

#include <string>
#include <vector>

namespace isakit::sail {

struct ImportOptions {
  /// The functions to import together with everything they reach. Every
  /// function without type parameters is imported when this list and that of
  /// the registers are empty.
  std::vector<std::string> roots;
  /// The registers to import whether or not a root reaches them.
  std::vector<std::string> registers;
  /// The functions whose calls a configuration cuts, which are imported as
  /// declarations unless they are roots too.
  std::vector<std::string> cuts;
};

struct ImportResult {
  mlir::OwningOpRef<mlir::ModuleOp> module;
  /// The number of functions and globals that could not be imported in full.
  /// Each failure is reported as a diagnostic. A failed function is left as a
  /// declaration, and one that refers to a definition that could not be
  /// imported traps where it does.
  unsigned failures = 0;
};

/// Imports a program. The context must have the func, cf, arith, ub, hw, ap,
/// var, and isa dialects loaded.
ImportResult importProgram(const Program &program, mlir::MLIRContext &context,
                           const ImportOptions &options = {});

} // namespace isakit::sail

#endif // ISAKIT_SAIL_IMPORT_H
