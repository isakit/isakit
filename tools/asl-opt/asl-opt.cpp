//===- asl-opt.cpp - ASL MLIR optimizer driver ----------------------------===//
//
// Main entry point for the asl-opt tool, which loads the ASL dialect and
// runs MLIR passes on .mlir files.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Transforms/Passes.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/Dialect/Func/Extensions/InlinerExtension.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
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
  mlir::PassPipelineRegistration<>(
      "fully-inline", "Aggressively inline all function calls",
      [](mlir::OpPassManager &pm) {
        pm.addPass(aslkit::createFullyInlinePass());
      });
  mlir::PassPipelineRegistration<>(
      "lower-asl-int-to-arith", "Lower asl.int ops to arith i64 ops",
      [](mlir::OpPassManager &pm) {
        pm.addPass(aslkit::createLowerAslIntToArithPass());
      });
  mlir::PassPipelineRegistration<>(
      "asl-uplift-while-to-for",
      "Uplift scf.while with asl.int ops to scf.for",
      [](mlir::OpPassManager &pm) {
        pm.addPass(aslkit::createUpliftWhileToForPass());
      });
  mlir::PassPipelineRegistration<>(
      "asl-unroll-loops", "Fully unroll all scf.for loops",
      [](mlir::OpPassManager &pm) {
        pm.addPass(aslkit::createUnrollLoopsPass());
      });

  mlir::DialectRegistry registry;
  registry.insert<aslkit::asl::ASLDialect>();
  registry.insert<mlir::arith::ArithDialect>();
  registry.insert<mlir::cf::ControlFlowDialect>();
  registry.insert<mlir::scf::SCFDialect>();
  registry.insert<mlir::ub::UBDialect>();
  registry.insert<mlir::func::FuncDialect>();
  mlir::func::registerInlinerExtension(registry);

  return mlir::asMainReturnCode(
      mlir::MlirOptMain(argc, argv, "ASL optimizer driver\n", registry));
}
