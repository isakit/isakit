//===- IRGen.h - ASL AST to MLIR conversion ---------------------*- C++ -*-===//
//
// Defines the interface for converting an ASL AST (from aslref's msgpack
// output) into the ASL MLIR dialect.
//
//===----------------------------------------------------------------------===//

#ifndef ASLKIT_IRGEN_IRGEN_H
#define ASLKIT_IRGEN_IRGEN_H

#include "aslkit/Frontend/AST.h"
#include "mlir/IR/BuiltinOps.h"

namespace aslkit {

struct IRGenOptions {
  /// If true, recognize stdlib functions (UInt, SignExtend, etc.) and emit
  /// them as IR ops. If false, emit them as regular function calls.
  bool builtins = true;

  /// Entry point function names. When non-empty, only these functions and
  /// their transitive callees are compiled (lazy compilation). When empty,
  /// all functions are compiled eagerly.
  std::vector<std::string> entryPoints;
};

/// Convert an ASL AST into MLIR operations in the ASL dialect, populating
/// the given module.
mlir::LogicalResult importASL(const ast::AST &ast, mlir::ModuleOp module,
                              const IRGenOptions &options = {});

} // namespace aslkit

#endif // ASLKIT_IRGEN_IRGEN_H
