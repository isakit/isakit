#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Var/Var.h"

#include "circt/Conversion/Passes.h"
#include "circt/Dialect/Comb/CombDialect.h"
#include "circt/Dialect/HW/HWDialect.h"
#include "mlir/Conversion/Passes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlow.h"
#include "mlir/Dialect/Func/Extensions/InlinerExtension.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/SMT/IR/SMTDialect.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/DialectRegistry.h"
#include "mlir/Tools/mlir-opt/MlirOptMain.h"
#include "mlir/Transforms/Passes.h"

int main(int argc, char **argv) {
  mlir::registerTransformsPasses();
  mlir::registerLiftControlFlowToSCFPass();
  mlir::registerSCFToControlFlowPass();
  circt::registerConvertCombToSMT();
  circt::registerConvertHWToSMT();

  mlir::DialectRegistry registry;
  registry.insert<mlir::arith::ArithDialect, mlir::cf::ControlFlowDialect,
                  mlir::func::FuncDialect, mlir::scf::SCFDialect,
                  mlir::smt::SMTDialect, mlir::ub::UBDialect,
                  circt::comb::CombDialect, circt::hw::HWDialect,
                  isakit::ap::APDialect, isakit::isa::ISADialect,
                  isakit::var::VarDialect>();
  mlir::func::registerInlinerExtension(registry);

  return mlir::asMainReturnCode(
      mlir::MlirOptMain(argc, argv, "isakit optimizer driver\n", registry));
}
