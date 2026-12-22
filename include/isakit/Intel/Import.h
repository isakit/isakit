//===- Import.h - Import of typed ISA ASTs into MLIR ------------*- C++ -*-===//
//
// Imports a typed Intel ISA program into the dynamic IR described in
// docs/Dialects.md.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_INTEL_IMPORT_H
#define ISAKIT_INTEL_IMPORT_H

#include "isakit/Intel/AST.h"

#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/OwningOpRef.h"

#include <string>
#include <vector>

namespace isakit::intel {

struct ImportOptions {
  /// The functions whose argument shapes the module gives, for roots that
  /// take arguments. A name also stands for its overloads.
  std::vector<std::string> roots;
};

struct ImportResult {
  mlir::OwningOpRef<mlir::ModuleOp> module;
  /// The number of functions, globals, and exception types that could not be
  /// imported. Each failure is reported as a diagnostic, and a failed
  /// function is left as a declaration.
  unsigned failures = 0;
};

/// Imports a program. The context must have the func, cf, arith, ub, hw, ap,
/// var, and isa dialects loaded.
ImportResult importProgram(const Program &program, mlir::MLIRContext &context,
                           const ImportOptions &options = {});

} // namespace isakit::intel

#endif // ISAKIT_INTEL_IMPORT_H
