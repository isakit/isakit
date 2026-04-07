//===- asl-opt.cpp - ASL MLIR optimizer driver ----------------------------===//
//
// Main entry point for the asl-opt tool, which loads the ASL dialect and
// runs MLIR passes on .mlir files.
//
//===----------------------------------------------------------------------===//

#include "aslkit/CodeGen/ExportC.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/Extensions/InlinerExtension.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/IR/DialectRegistry.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/Conversion/ControlFlowToSCF/ControlFlowToSCF.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Pass/PassRegistry.h"
#include "mlir/Transforms/Passes.h"
#include "mlir/Tools/mlir-opt/MlirOptMain.h"

int main(int argc, char **argv) {
  mlir::registerTransformsPasses();
  mlir::PassPipelineRegistration<>(
      "lift-cf-to-scf", "Lift ControlFlow dialect to SCF dialect",
      [](mlir::OpPassManager &pm) {
        pm.addPass(mlir::createLiftControlFlowToSCFPass());
      });

  mlir::PassPipelineRegistration<>("export-c", "Emit C code from ASL IR",
                                   [](mlir::OpPassManager &pm) {
                                     pm.addPass(aslkit::createExportCPass());
                                   });

  mlir::DialectRegistry registry;
  registry.insert<aslkit::asl::ASLDialect>();
  registry.insert<mlir::arith::ArithDialect>();
  registry.insert<mlir::cf::ControlFlowDialect>();
  registry.insert<mlir::func::FuncDialect>();
  mlir::func::registerInlinerExtension(registry);
  registry.insert<mlir::scf::SCFDialect>();

  return mlir::asMainReturnCode(
      mlir::MlirOptMain(argc, argv, "ASL optimizer driver\n", registry));
}
