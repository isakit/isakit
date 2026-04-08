//===- UnrollLoops.cpp - Fully unroll all scf.for loops -------------------===//
//
// This pass fully unrolls all scf.for loops with constant bounds.
// Loops that cannot be unrolled (non-constant bounds) are left as-is.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Transforms/Passes.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/SCF/Utils/Utils.h"
#include "mlir/IR/BuiltinOps.h"

using namespace mlir;

namespace {

struct UnrollLoopsPass
    : public PassWrapper<UnrollLoopsPass, OperationPass<>> {

  StringRef getArgument() const override { return "asl-unroll-loops"; }
  StringRef getDescription() const override {
    return "Fully unroll all scf.for loops with constant bounds";
  }

  void runOnOperation() override {
    SmallVector<scf::ForOp> loops;
    getOperation()->walk([&](scf::ForOp op) { loops.push_back(op); });

    for (scf::ForOp loop : loops)
      (void)loopUnrollFull(loop);
  }
};

} // namespace

namespace aslkit {

std::unique_ptr<Pass> createUnrollLoopsPass() {
  return std::make_unique<UnrollLoopsPass>();
}

} // namespace aslkit
