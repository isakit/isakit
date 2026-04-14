#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APPasses.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "slkit/Dialect/AP/APUtils.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/IR/IRMapping.h"
#include "llvm/ADT/SmallPtrSet.h"
#include "llvm/ADT/SmallVector.h"

using namespace mlir;
using namespace slkit::ap;

namespace slkit {
namespace ap {
#define GEN_PASS_DEF_APEXPANDCONSTRAINTS
#include "slkit/Dialect/AP/Passes.h.inc"
} // namespace ap
} // namespace slkit

namespace {

// Create an ap.constant for the given int64_t value.
static Value makeConst(OpBuilder &builder, Location loc, Type intTy,
                        int64_t val) {
  unsigned bits = APInt(64, val, true).getSignificantBits();
  if (bits == 0)
    bits = 1;
  auto attr = IntegerAttr::get(IntegerType::get(builder.getContext(), bits),
                               APInt(bits, val, true));
  return ConstantOp::create(builder, loc, intTy, attr);
}

// Build a nested scf.if chain that compares the AP value against each
// possible constant and yields the corresponding ap.constant.
static Value buildIfChain(OpBuilder &builder, Location loc, Value apVal,
                           ArrayRef<int64_t> values) {
  assert(!values.empty());
  auto intTy = apVal.getType();

  if (values.size() == 1)
    return makeConst(builder, loc, intTy, values[0]);

  int64_t headVal = values[0];
  ArrayRef<int64_t> tail = values.drop_front();

  Value cmpConst = makeConst(builder, loc, intTy, headVal);
  Value eq = CmpIOp::create(builder, loc, builder.getI1Type(),
                             Predicate::EQ, apVal, cmpConst);

  auto ifOp = scf::IfOp::create(
      builder, loc, eq,
      [&](OpBuilder &b, Location loc) {
        scf::YieldOp::create(b, loc, cmpConst);
      },
      [&](OpBuilder &b, Location loc) {
        Value rest = buildIfChain(b, loc, apVal, tail);
        scf::YieldOp::create(b, loc, rest);
      });

  return ifOp.getResult(0);
}

// Sink transitive users of AP-typed scf.if results into both branches.
// When an scf.if yields !ap.bits or !ap.int and pure ops after it
// transitively depend on the result, clone those ops into both branches so
// that each branch sees a concrete value and downstream lowering (APToComb,
// APToArith) can resolve widths/ranges statically.
static void sinkIfUsers(func::FuncOp func) {
  SmallVector<scf::IfOp> ifOps;
  func.walk([&](scf::IfOp ifOp) {
    if (!ifOp.elseBlock())
      return;
    if (ifOp.getNumResults() != 1)
      return;
    if (!isa<BitsType, IntType>(ifOp.getResult(0).getType()))
      return;
    ifOps.push_back(ifOp);
  });

  for (auto ifOp : ifOps) {
    // The ifOp may have been erased if it was nested inside an outer scf.if
    // that was already processed and replaced.
    if (!ifOp->getBlock())
      continue;
    Value apResult = ifOp.getResult(0);
    Block *parentBlock = ifOp->getBlock();

    // Collect ops to sink by walking the block in order after the scf.if.
    // An op is sinkable if it transitively uses the scf.if result, is pure,
    // has no regions, and all its operands either dominate the scf.if or
    // are themselves sinkable.
    SmallVector<Operation *> toSink;
    llvm::SmallPtrSet<Operation *, 16> sinkSet;

    for (auto it = std::next(ifOp->getIterator());
         it != parentBlock->end(); ++it) {
      Operation *op = &*it;

      bool usesResult = false;
      for (auto operand : op->getOperands()) {
        if (operand == apResult) {
          usesResult = true;
          break;
        }
        if (auto *defOp = operand.getDefiningOp()) {
          if (sinkSet.contains(defOp)) {
            usesResult = true;
            break;
          }
        }
      }
      if (!usesResult)
        continue;

      if (!isPure(op) || op->getNumRegions() > 0 ||
          op->hasTrait<OpTrait::IsTerminator>())
        continue;

      bool canSink = true;
      for (auto operand : op->getOperands()) {
        if (operand == apResult)
          continue;
        auto *defOp = operand.getDefiningOp();
        if (!defOp) // block argument -- dominates
          continue;
        if (defOp->getBlock() != parentBlock) // different block -- dominates
          continue;
        if (defOp->isBeforeInBlock(ifOp)) // before scf.if -- dominates
          continue;
        if (sinkSet.contains(defOp))
          continue;
        canSink = false;
        break;
      }
      if (!canSink)
        continue;

      sinkSet.insert(op);
      toSink.push_back(op);
    }

    if (toSink.empty())
      continue;

    // Identify values produced by sunk ops that have users outside the set.
    SmallVector<Value> externalResults;
    for (auto *op : toSink) {
      for (auto res : op->getResults()) {
        for (auto *user : res.getUsers()) {
          if (!sinkSet.contains(user)) {
            externalResults.push_back(res);
            break;
          }
        }
      }
    }

    bool resultUsedExternally =
        llvm::any_of(apResult.getUsers(),
                     [&](Operation *user) { return !sinkSet.contains(user); });

    // Clone original branch content + sunk ops into a new branch.
    auto buildBranch = [&](OpBuilder &b, Location loc, Block *origBranch) {
      IRMapping mapping;
      for (auto &op : origBranch->without_terminator())
        b.clone(op, mapping);

      auto yield = cast<scf::YieldOp>(origBranch->getTerminator());
      mapping.map(apResult, mapping.lookupOrDefault(yield.getOperand(0)));

      for (auto *op : toSink)
        b.clone(*op, mapping);

      SmallVector<Value> yieldVals;
      if (resultUsedExternally)
        yieldVals.push_back(mapping.lookupOrDefault(yield.getOperand(0)));
      for (auto res : externalResults)
        yieldVals.push_back(mapping.lookup(res));
      scf::YieldOp::create(b, loc, yieldVals);
    };

    OpBuilder builder(ifOp);
    auto newIfOp = scf::IfOp::create(
        builder, ifOp.getLoc(), ifOp.getCondition(),
        [&](OpBuilder &b, Location loc) {
          buildBranch(b, loc, ifOp.thenBlock());
        },
        [&](OpBuilder &b, Location loc) {
          buildBranch(b, loc, ifOp.elseBlock());
        });

    // Replace external uses with new scf.if results.
    unsigned idx = 0;
    if (resultUsedExternally) {
      apResult.replaceUsesWithIf(newIfOp.getResult(idx),
                                 [&](OpOperand &use) {
                                   return !sinkSet.contains(use.getOwner());
                                 });
      idx++;
    }
    for (auto res : externalResults) {
      res.replaceUsesWithIf(newIfOp.getResult(idx), [&](OpOperand &use) {
        return !sinkSet.contains(use.getOwner());
      });
      idx++;
    }

    // Erase sunk ops (reverse order) then old scf.if.
    for (auto *op : llvm::reverse(toSink))
      op->erase();
    ifOp.erase();
  }
}

struct ExpandConstraintsPass
    : public slkit::ap::impl::APExpandConstraintsBase<ExpandConstraintsPass> {
  using Base::Base;
  void runOnOperation() override;
};

} // namespace

void ExpandConstraintsPass::runOnOperation() {
  auto func = getOperation();

  SmallVector<ConstrainOp> toExpand;
  func.walk([&](ConstrainOp op) {
    SmallVector<int64_t> values;
    if (enumerateConstrainValues(op, maxValues, values))
      toExpand.push_back(op);
  });

  for (auto constrainOp : toExpand) {
    SmallVector<int64_t> values;
    enumerateConstrainValues(constrainOp, maxValues, values);

    OpBuilder builder(constrainOp);
    Value result = buildIfChain(builder, constrainOp.getLoc(),
                                constrainOp.getInput(), values);
    constrainOp.getResult().replaceAllUsesWith(result);
    constrainOp.erase();
  }

  // Sink transitive users of AP-typed scf.if results into branches.
  sinkIfUsers(func);
}
