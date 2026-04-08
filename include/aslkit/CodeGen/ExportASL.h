//===- ExportASL.h - Export ASL IR back to ASL syntax ------------*- C++ -*-===//
//
// This file declares the ASL emission entry points.
//
//===----------------------------------------------------------------------===//

#ifndef ASLKIT_CODEGEN_EXPORTASL_H
#define ASLKIT_CODEGEN_EXPORTASL_H

#include "mlir/Pass/Pass.h"
#include "mlir/Support/LogicalResult.h"

namespace mlir {
class ModuleOp;
} // namespace mlir

namespace llvm {
class raw_ostream;
} // namespace llvm

namespace aslkit {

/// Emit ASL code for the given module.
mlir::LogicalResult exportASL(mlir::ModuleOp module, llvm::raw_ostream &os);

/// Create a pass that emits ASL code to stdout.
std::unique_ptr<mlir::Pass> createExportASLPass();

/// Create a pass that emits ASL code to the given stream.
std::unique_ptr<mlir::Pass> createExportASLPass(llvm::raw_ostream &os);

} // namespace aslkit

#endif // ASLKIT_CODEGEN_EXPORTASL_H
