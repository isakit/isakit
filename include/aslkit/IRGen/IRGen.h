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

/// Convert an ASL AST into MLIR operations in the ASL dialect, populating
/// the given module.
mlir::LogicalResult importASL(const ast::AST &ast, mlir::ModuleOp module);

} // namespace aslkit

#endif // ASLKIT_IRGEN_IRGEN_H
