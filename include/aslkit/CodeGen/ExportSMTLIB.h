//===- ExportSMTLIB.h - Export ASL IR to SMT-LIB ----------------*- C++ -*-===//
//
// This file declares the SMT-LIB emission entry points.
//
//===----------------------------------------------------------------------===//

#ifndef ASLKIT_CODEGEN_EXPORTSMTLIB_H
#define ASLKIT_CODEGEN_EXPORTSMTLIB_H

#include "mlir/Pass/Pass.h"
#include "mlir/Support/LogicalResult.h"

namespace mlir {
class ModuleOp;
} // namespace mlir

namespace llvm {
class raw_ostream;
} // namespace llvm

namespace aslkit {

/// Emit SMT-LIB code for the given module.
mlir::LogicalResult exportSMTLIB(mlir::ModuleOp module, llvm::raw_ostream &os);

/// Create a pass that emits SMT-LIB code to stdout.
std::unique_ptr<mlir::Pass> createExportSMTLIBPass();

/// Create a pass that emits SMT-LIB code to the given stream.
std::unique_ptr<mlir::Pass> createExportSMTLIBPass(llvm::raw_ostream &os);

} // namespace aslkit

#endif // ASLKIT_CODEGEN_EXPORTSMTLIB_H
