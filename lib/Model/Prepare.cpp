//===- Prepare.cpp - Structured control flow for the backends -------------===//
//
// The partial evaluator proves the exits that end with isa.unreachable
// infeasible, so they return poison values instead, and every exit of a
// residual function returns. The acyclic control flow then becomes scf.if
// and scf.index_switch with results.
//
//===----------------------------------------------------------------------===//

#include "isakit/Model/Model.h"

#include "mlir/Conversion/ControlFlowToSCF/ControlFlowToSCF.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/Pass/PassManager.h"
#include "mlir/Transforms/Passes.h"

using namespace mlir;
namespace ISA = isakit::isa;

LogicalResult isakit::model::prepare(ModuleOp module, StringRef backend) {
  if (ISA::getStage(module) == ISA::Stage::Dynamic)
    return module.emitError("the " + backend +
                            " backend requires static IR, but the module is "
                            "dynamic IR");
  SmallVector<ISA::UnreachableOp> exits;
  module.walk([&](ISA::UnreachableOp op) { exits.push_back(op); });
  for (ISA::UnreachableOp op : exits) {
    auto func = op->getParentOfType<func::FuncOp>();
    OpBuilder b(op);
    SmallVector<Value> values;
    for (Type t : func.getResultTypes())
      values.push_back(ub::PoisonOp::create(b, op.getLoc(), t));
    func::ReturnOp::create(b, op.getLoc(), values);
    op.erase();
  }
  PassManager pm(module.getContext());
  pm.addPass(createLiftControlFlowToSCFPass());
  pm.addPass(createCanonicalizerPass());
  pm.addPass(createCSEPass());
  return pm.run(module);
}
