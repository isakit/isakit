//===- Simplify.cpp - Simplification of the static IR ---------------------===//

#include "isakit/Specialize/PartialEvaluator.h"

#include "mlir/Pass/PassManager.h"
#include "mlir/Transforms/Passes.h"

mlir::LogicalResult isakit::spec::simplify(mlir::ModuleOp module) {
  mlir::PassManager pm(module.getContext());
  // Each top-level operation is simplified independently and in parallel.
  mlir::OpPassManager &functions = pm.nestAny();
  functions.addPass(mlir::createCanonicalizerPass());
  functions.addPass(mlir::createCSEPass());
  // Values that CSE merges may make operations foldable, such as a comparison
  // of a value with itself.
  functions.addPass(mlir::createCanonicalizerPass());
  return pm.run(module);
}
