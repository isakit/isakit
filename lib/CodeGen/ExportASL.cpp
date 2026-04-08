//===- ExportASL.cpp - Export ASL IR back to ASL syntax --------------------===//
//
// This file implements the ASL code emission backend.
//
//===----------------------------------------------------------------------===//

#include "aslkit/CodeGen/ExportASL.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/IR/BuiltinOps.h"
#include "llvm/Support/raw_ostream.h"

using namespace mlir;

namespace aslkit {

LogicalResult exportASL(ModuleOp module, llvm::raw_ostream &os) {
  module->emitError("ASL backend not yet implemented");
  return failure();
}

//===----------------------------------------------------------------------===//
// ExportASL pass
//===----------------------------------------------------------------------===//

namespace {
struct ExportASLPass
    : public PassWrapper<ExportASLPass, OperationPass<ModuleOp>> {
  ExportASLPass(llvm::raw_ostream &os) : os(os) {}

  StringRef getArgument() const override { return "export-asl"; }
  StringRef getDescription() const override {
    return "Emit ASL code from ASL IR";
  }

  void runOnOperation() override {
    if (failed(exportASL(getOperation(), os)))
      signalPassFailure();
  }

private:
  llvm::raw_ostream &os;
};
} // namespace

std::unique_ptr<Pass> createExportASLPass() {
  return std::make_unique<ExportASLPass>(llvm::outs());
}

std::unique_ptr<Pass> createExportASLPass(llvm::raw_ostream &os) {
  return std::make_unique<ExportASLPass>(os);
}

} // namespace aslkit
