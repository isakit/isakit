#include "slkit/Conversion/ConversionPasses.h"
#include "circt/Dialect/Comb/CombOps.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"

using namespace mlir;

namespace slkit {
#define GEN_PASS_DEF_SCFTOCOMB
#include "slkit/Conversion/Passes.h.inc"
} // namespace slkit

namespace {

struct SCFToCombPass : public slkit::impl::SCFToCombBase<SCFToCombPass> {
  using Base::Base;
  void runOnOperation() override;
};

} // namespace

void SCFToCombPass::runOnOperation() {
  auto func = getOperation();

  // Collect scf.if ops. Walk visits parents before children, so reversing
  // gives us innermost-first processing order.
  SmallVector<scf::IfOp> ifOps;
  func.walk([&](scf::IfOp op) { ifOps.push_back(op); });

  for (scf::IfOp ifOp : llvm::reverse(ifOps)) {
    OpBuilder builder(ifOp);
    Location loc = ifOp.getLoc();
    Value cond = ifOp.getCondition();

    // Inline then-region ops before the scf.if.
    Block *thenBlock = ifOp.thenBlock();
    auto thenYield = cast<scf::YieldOp>(thenBlock->getTerminator());
    SmallVector<Value> thenVals(thenYield.getOperands());
    thenYield->erase();
    builder.setInsertionPoint(ifOp);
    for (auto &op : llvm::make_early_inc_range(*thenBlock))
      op.moveBefore(ifOp);

    // Inline else-region ops if present.
    SmallVector<Value> elseVals;
    if (!ifOp.getElseRegion().empty()) {
      Block *elseBlock = ifOp.elseBlock();
      auto elseYield = cast<scf::YieldOp>(elseBlock->getTerminator());
      elseVals = SmallVector<Value>(elseYield.getOperands());
      elseYield->erase();
      for (auto &op : llvm::make_early_inc_range(*elseBlock))
        op.moveBefore(ifOp);
    }

    // Create comb.mux for each result.
    builder.setInsertionPoint(ifOp);
    SmallVector<Value> results;
    for (unsigned i = 0; i < ifOp.getNumResults(); ++i) {
      Value mux = circt::comb::MuxOp::create(builder, loc, cond, thenVals[i],
                                              elseVals[i], false);
      results.push_back(mux);
    }

    ifOp.replaceAllUsesWith(results);
    ifOp.erase();
  }
}
