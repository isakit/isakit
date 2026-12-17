//===- Simplify.cpp - Simplification of the static IR ---------------------===//

#include "isakit/Specialize/PartialEvaluator.h"

#include "mlir/Pass/PassManager.h"
#include "mlir/Transforms/Passes.h"

mlir::LogicalResult isakit::spec::simplify(mlir::ModuleOp module) {
  mlir::PassManager pm(module.getContext());
  pm.addPass(mlir::createCanonicalizerPass());
  pm.addPass(mlir::createCSEPass());
  return pm.run(module);
}
