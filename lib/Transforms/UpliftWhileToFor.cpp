//===- UpliftWhileToFor.cpp - Uplift scf.while to scf.for for ASL ---------===//
//
// This pass uplifts scf.while loops that use asl.le_int/asl.add_int as their
// condition and step to scf.for loops with i64 induction variables. This
// enables MLIR's built-in loop unrolling.
//
// Derived from mlir/lib/Dialect/SCF/Transforms/UpliftWhileToFor.cpp.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Transforms/Passes.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/Dialect/SCF/Utils/Utils.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/Dominance.h"
#include "mlir/IR/PatternMatch.h"
#include "mlir/Transforms/GreedyPatternRewriteDriver.h"

using namespace mlir;
using namespace aslkit::asl;

namespace {

/// Try to convert an asl.int SSA value (expected to be an IntConstantOp) to
/// an i64 arith.constant. Returns nullptr if the value is not a constant or
/// doesn't fit in i64.
static Value tryConvertToI64(Value val, PatternRewriter &rewriter,
                             Location loc) {
  auto constOp = val.getDefiningOp<IntConstantOp>();
  if (!constOp)
    return nullptr;
  APInt apVal = constOp.getValue();
  if (!apVal.isSignedIntN(64))
    return nullptr;
  return arith::ConstantIntOp::create(rewriter, loc, apVal.getSExtValue(), 64);
}

struct UpliftAslWhileToFor : public OpRewritePattern<scf::WhileOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(scf::WhileOp loop,
                                PatternRewriter &rewriter) const override {
    Block *beforeBody = loop.getBeforeBody();

    // The before block must have a single op (the comparison) plus the
    // terminator (scf.condition).
    if (!llvm::hasSingleElement(beforeBody->without_terminator()))
      return failure();

    // The comparison must be asl.le_int.
    auto cmp = dyn_cast<LeIntOp>(beforeBody->front());
    if (!cmp)
      return failure();

    scf::ConditionOp beforeTerm = loop.getConditionOp();
    if (!cmp->hasOneUse() || beforeTerm.getCondition() != cmp.getResult())
      return failure();

    // All before block args must be directly forwarded to the condition.
    if (ValueRange(beforeBody->getArguments()) != beforeTerm.getArgs())
      return failure();

    // Identify the induction variable: it must be one of the cmp operands
    // and a before block argument. The other operand is the upper bound.
    BlockArgument inductionVar;
    Value ubAslInt;
    DominanceInfo dom;

    // asl.le_int %iv, %ub -> for %iv in [lb, ub]
    if (auto arg = dyn_cast<BlockArgument>(cmp.getLhs());
        arg && arg.getOwner() == beforeBody &&
        dom.properlyDominates(cmp.getRhs(), loop)) {
      inductionVar = arg;
      ubAslInt = cmp.getRhs();
    } else {
      return failure();
    }

    // The induction var must have exactly 2 uses: cmp and condition forwarding.
    if (!llvm::hasNItems(inductionVar.getUses(), 2))
      return failure();

    // Find the step: the yield in the after block must have an asl.add_int
    // of the induction var and a constant step for the induction var's slot.
    Block *afterBody = loop.getAfterBody();
    scf::YieldOp afterTerm = loop.getYieldOp();
    unsigned argNumber = inductionVar.getArgNumber();
    Value afterTermIndArg = afterTerm.getResults()[argNumber];

    Value inductionVarAfter = afterBody->getArgument(argNumber);

    auto addOp = afterTermIndArg.getDefiningOp<AddIntOp>();
    if (!addOp)
      return failure();

    Value stepAslInt;
    if (addOp.getLhs() == inductionVarAfter) {
      stepAslInt = addOp.getRhs();
    } else if (addOp.getRhs() == inductionVarAfter) {
      stepAslInt = addOp.getLhs();
    } else {
      return failure();
    }

    if (!dom.properlyDominates(stepAslInt, loop))
      return failure();

    Value lbAslInt = loop.getInits()[argNumber];

    // Convert lb, ub, step from asl.int constants to i64.
    Location loc = loop.getLoc();
    Value lb = tryConvertToI64(lbAslInt, rewriter, loc);
    Value ub = tryConvertToI64(ubAslInt, rewriter, loc);
    Value step = tryConvertToI64(stepAslInt, rewriter, loc);
    if (!lb || !ub || !step)
      return failure();

    // asl.le_int is inclusive (<=), but scf.for is exclusive (<).
    // Adjust: ub_exclusive = ub + step.
    Value ubExclusive = arith::AddIOp::create(rewriter, loc, ub, step);

    // Build iter_args: all inits except the induction variable.
    SmallVector<Value> newInits;
    for (auto [i, init] : llvm::enumerate(loop.getInits())) {
      if (i != argNumber)
        newInits.push_back(init);
    }

    auto emptyBuilder = [](OpBuilder &, Location, Value, ValueRange) {};
    auto forOp = scf::ForOp::create(rewriter, loc, lb, ubExclusive, step,
                                    newInits, emptyBuilder);

    Block *newBody = forOp.getBody();

    // Map after block args to for body args.
    // The induction var (i64) needs a cast back to !asl.int for uses in the
    // loop body that expect !asl.int.
    SmallVector<Value> argMapping;
    for (unsigned i = 0; i < afterBody->getNumArguments(); ++i) {
      if (i == argNumber) {
        // Cast i64 induction var -> !asl.int.
        rewriter.setInsertionPointToStart(newBody);
        Value ivI64 = newBody->getArgument(0); // scf.for IV is always arg 0
        Value ivAslInt = IntConstantOp::create(
            rewriter, loc,
            IntegerAttr::get(IntegerType::get(getContext(), 64), 0));
        // We can't use IntConstantOp for a non-constant. Use
        // unrealized_conversion_cast instead.
        ivAslInt = UnrealizedConversionCastOp::create(
                       rewriter, loc, IntType::get(getContext()), ivI64)
                       .getResult(0);
        argMapping.push_back(ivAslInt);
      } else {
        // iter_args: skip the induction var slot.
        unsigned iterIdx = (i < argNumber) ? i + 1 : i;
        argMapping.push_back(newBody->getArgument(iterIdx));
      }
    }

    // Move the after body into the for body.
    rewriter.setInsertionPointToEnd(newBody);
    rewriter.inlineBlockBefore(afterBody, newBody, newBody->end(), argMapping);

    // Replace the yield: drop the induction variable from the yield args.
    auto term = cast<scf::YieldOp>(newBody->getTerminator());
    SmallVector<Value> newYieldArgs;
    for (auto [i, arg] : llvm::enumerate(term.getResults())) {
      if (i != argNumber)
        newYieldArgs.push_back(arg);
    }
    rewriter.setInsertionPoint(term);
    rewriter.replaceOpWithNewOp<scf::YieldOp>(term, newYieldArgs);

    // Replace the while results.
    // For the induction var result, compute the final value.
    // After a loop for i in [lb, ub_exclusive, step), the final i is
    // the last value that satisfied the condition. For simplicity, insert
    // a cast of the asl.int upper bound.
    rewriter.setInsertionPointAfter(forOp);
    SmallVector<Value> newResults;
    for (auto [i, _] : llvm::enumerate(loop.getResults())) {
      if (i == argNumber) {
        // Final induction var value: the ub from the original loop.
        // After the loop, the induction var should be ub + step (past the
        // end), but the while loop's semantics return the last value that
        // passed the condition. Use ub + step cast to !asl.int.
        Value finalIv = UnrealizedConversionCastOp::create(
                            rewriter, loc, IntType::get(getContext()), ubExclusive)
                            .getResult(0);
        newResults.push_back(finalIv);
      } else {
        unsigned iterIdx = (i < argNumber) ? i : i - 1;
        newResults.push_back(forOp.getResult(iterIdx));
      }
    }

    rewriter.replaceOp(loop, newResults);
    return success();
  }
};

struct UpliftWhileToForPass
    : public PassWrapper<UpliftWhileToForPass, OperationPass<>> {

  StringRef getArgument() const override { return "asl-uplift-while-to-for"; }
  StringRef getDescription() const override {
    return "Uplift scf.while with asl.int ops to scf.for";
  }

  void runOnOperation() override {
    RewritePatternSet patterns(&getContext());
    patterns.add<UpliftAslWhileToFor>(&getContext());
    if (failed(applyPatternsGreedily(getOperation(), std::move(patterns))))
      signalPassFailure();
  }
};

} // namespace

namespace aslkit {

std::unique_ptr<Pass> createUpliftWhileToForPass() {
  return std::make_unique<UpliftWhileToForPass>();
}

} // namespace aslkit
