#include "slkit/Conversion/ConversionPasses.h"
#include "slkit/Dialect/AP/APDialect.h"
#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APPasses.h"
#include "slkit/Dialect/Dyn/DynDialect.h"
#include "slkit/Dialect/Dyn/DynOps.h"
#include "slkit/Dialect/Dyn/DynPasses.h"
#include "slkit/Dialect/ECF/ECFDialect.h"
#include "slkit/Dialect/ECF/ECFOps.h"
#include "slkit/Dialect/Var/VarDialect.h"
#include "slkit/Dialect/Var/VarOps.h"
#include "slkit/Dialect/Var/VarPasses.h"
#include "circt/Dialect/Comb/CombDialect.h"
#include "circt/Dialect/HW/HWDialect.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/EmitC/IR/EmitC.h"
#include "mlir/Dialect/SMT/IR/SMTOps.h"
#include "mlir/Dialect/ControlFlow/IR/ControlFlowOps.h"
#include "mlir/Dialect/Func/Extensions/InlinerExtension.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/DialectRegistry.h"
#include "mlir/IR/MLIRContext.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Pass/PassRegistry.h"
#include "mlir/Tools/mlir-opt/MlirOptMain.h"
#include "mlir/Transforms/Passes.h"

int main(int argc, char **argv) {
  mlir::registerTransformsPasses();
  slkit::registerPasses();
  slkit::ap::registerPasses();
  slkit::dyn::registerPasses();
  slkit::var::registerPasses();

  mlir::DialectRegistry registry;
  registry.insert<slkit::ap::APDialect>();
  registry.insert<slkit::dyn::DynDialect>();
  registry.insert<slkit::ecf::ECFDialect>();
  registry.insert<slkit::var::VarDialect>();
  registry.insert<circt::comb::CombDialect>();
  registry.insert<circt::hw::HWDialect>();
  registry.insert<mlir::arith::ArithDialect>();
  registry.insert<mlir::emitc::EmitCDialect>();
  registry.insert<mlir::smt::SMTDialect>();
  registry.insert<mlir::cf::ControlFlowDialect>();
  registry.insert<mlir::scf::SCFDialect>();
  registry.insert<mlir::ub::UBDialect>();
  registry.insert<mlir::func::FuncDialect>();
  mlir::func::registerInlinerExtension(registry);

  return mlir::asMainReturnCode(
      mlir::MlirOptMain(argc, argv, "SLKit optimizer driver\n", registry));
}
