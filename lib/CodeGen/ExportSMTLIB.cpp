//===- ExportSMTLIB.cpp - Export ASL IR to SMT-LIB ------------------------===//
//
// This file implements the SMT-LIB code emission backend.
//
//===----------------------------------------------------------------------===//

#include "aslkit/CodeGen/ExportSMTLIB.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/IR/BuiltinOps.h"
#include "llvm/Support/raw_ostream.h"

using namespace mlir;

namespace aslkit {

LogicalResult exportSMTLIB(ModuleOp module, llvm::raw_ostream &os) {
  module->emitError("SMT-LIB backend not yet implemented");
  return failure();
}

//===----------------------------------------------------------------------===//
// ExportSMTLIB pass
//===----------------------------------------------------------------------===//

namespace {
struct ExportSMTLIBPass
    : public PassWrapper<ExportSMTLIBPass, OperationPass<ModuleOp>> {
  ExportSMTLIBPass(llvm::raw_ostream &os) : os(os) {}

  StringRef getArgument() const override { return "export-smtlib"; }
  StringRef getDescription() const override {
    return "Emit SMT-LIB code from ASL IR";
  }

  void runOnOperation() override {
    if (failed(exportSMTLIB(getOperation(), os)))
      signalPassFailure();
  }

private:
  llvm::raw_ostream &os;
};
} // namespace

std::unique_ptr<Pass> createExportSMTLIBPass() {
  return std::make_unique<ExportSMTLIBPass>(llvm::outs());
}

std::unique_ptr<Pass> createExportSMTLIBPass(llvm::raw_ostream &os) {
  return std::make_unique<ExportSMTLIBPass>(os);
}

} // namespace aslkit
