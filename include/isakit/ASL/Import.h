//===- Import.h - Import of typed ASL ASTs into MLIR ------------*- C++ -*-===//
//
// Imports a typed ASL program into the dynamic IR described in
// docs/Dialects.md.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_ASL_IMPORT_H
#define ISAKIT_ASL_IMPORT_H

#include "isakit/ASL/AST.h"

#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/OwningOpRef.h"

namespace isakit::asl {

struct ImportResult {
  mlir::OwningOpRef<mlir::ModuleOp> module;
  /// The number of subprograms and globals that could not be imported. Each
  /// failure is reported as a diagnostic, and a failed subprogram is left as
  /// a declaration.
  unsigned failures = 0;
};

/// Imports a program. The context must have the func, cf, arith, ub, hw, ap,
/// var, and isa dialects loaded.
ImportResult importProgram(const Program &program, mlir::MLIRContext &context);

} // namespace isakit::asl

#endif // ISAKIT_ASL_IMPORT_H
