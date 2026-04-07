//===- ExportC.h - Export ASL IR to C code ----------------------*- C++ -*-===//
//
// This file declares the C code emission entry points.
//
//===----------------------------------------------------------------------===//

#ifndef ASLKIT_CODEGEN_EXPORTC_H
#define ASLKIT_CODEGEN_EXPORTC_H

#include "mlir/Pass/Pass.h"
#include "mlir/Support/LogicalResult.h"
#include "llvm/ADT/STLFunctionalExtras.h"

namespace mlir {
class ModuleOp;
} // namespace mlir

namespace llvm {
class raw_ostream;
} // namespace llvm

namespace aslkit {

struct ExportCOptions {
  /// Number of output files to split function definitions across.
  /// 1 means a single file, N > 1 means N files for parallel compilation.
  unsigned splitCount = 1;
};

/// Emit a C header containing type declarations and function forward
/// declarations for all functions in the module.
mlir::LogicalResult exportCHeader(mlir::ModuleOp module, llvm::raw_ostream &os);

/// Emit C function definitions for the module. When options.splitCount > 1,
/// the caller provides a callback that returns the output stream for each
/// split file index.
mlir::LogicalResult
exportC(mlir::ModuleOp module,
        llvm::function_ref<llvm::raw_ostream &(unsigned splitIndex)> getStream,
        const ExportCOptions &options = {});

/// Convenience: emit everything (header + definitions) to a single stream.
mlir::LogicalResult exportC(mlir::ModuleOp module, llvm::raw_ostream &os);

/// Create a pass that emits C code to stdout.
std::unique_ptr<mlir::Pass> createExportCPass();

/// Create a pass that emits C code to the given stream.
std::unique_ptr<mlir::Pass> createExportCPass(llvm::raw_ostream &os);

} // namespace aslkit

#endif // ASLKIT_CODEGEN_EXPORTC_H
