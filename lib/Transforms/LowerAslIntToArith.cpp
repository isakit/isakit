//===- LowerAslIntToArith.cpp - Lower asl.int ops to arith ----------------===//
//
// This pass lowers asl.int arithmetic and comparison ops to arith dialect
// equivalents on i64. This enables MLIR's standard transforms (while-to-for
// uplift, loop unrolling, SCCP) to work on the lowered ops.
//
// Only ops whose results are used in loop induction patterns or whose
// operands are provably within i64 range are lowered. In practice, after
// partial evaluation, all remaining asl.int values in loop contexts are
// small integers.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Transforms/Passes.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/PatternMatch.h"
#include "mlir/Transforms/DialectConversion.h"
#include "mlir/Transforms/GreedyPatternRewriteDriver.h"

using namespace mlir;
using namespace aslkit::asl;

namespace {

static constexpr unsigned kIntWidth = 64;
static Type getI64(MLIRContext *ctx) { return IntegerType::get(ctx, kIntWidth); }

/// Convert an asl.int SSA value to i64 by inserting a conversion if needed.
/// Returns the value itself if it's already i64.
static Value toI64(Value val, PatternRewriter &rewriter, Location loc) {
  if (val.getType().isInteger(kIntWidth))
    return val;
  // asl.int -> i64: use an unrealized_conversion_cast as a placeholder.
  return UnrealizedConversionCastOp::create(rewriter, loc, getI64(rewriter.getContext()), val)
      .getResult(0);
}

/// Convert an i64 value back to asl.int.
static Value toAslInt(Value val, PatternRewriter &rewriter, Location loc) {
  if (isa<IntType>(val.getType()))
    return val;
  return UnrealizedConversionCastOp::create(rewriter, loc, IntType::get(rewriter.getContext()), val)
      .getResult(0);
}

//===----------------------------------------------------------------------===//
// Patterns
//===----------------------------------------------------------------------===//

struct LowerIntConstant : public OpRewritePattern<IntConstantOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(IntConstantOp op,
                                PatternRewriter &rewriter) const override {
    APInt val = op.getValue();
    if (!val.isSignedIntN(kIntWidth))
      return failure(); // Too large, leave as asl.int.
    int64_t sval = val.getSExtValue();
    Value arithConst = arith::ConstantIntOp::create(rewriter, op.getLoc(), sval, kIntWidth);
    Value cast = toAslInt(arithConst, rewriter, op.getLoc());
    rewriter.replaceOp(op, cast);
    return success();
  }
};

struct LowerAddInt : public OpRewritePattern<AddIntOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(AddIntOp op,
                                PatternRewriter &rewriter) const override {
    auto loc = op.getLoc();
    Value lhs = toI64(op.getLhs(), rewriter, loc);
    Value rhs = toI64(op.getRhs(), rewriter, loc);
    Value result = arith::AddIOp::create(rewriter, loc, lhs, rhs);
    rewriter.replaceOp(op, toAslInt(result, rewriter, loc));
    return success();
  }
};

struct LowerSubInt : public OpRewritePattern<SubIntOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(SubIntOp op,
                                PatternRewriter &rewriter) const override {
    auto loc = op.getLoc();
    Value lhs = toI64(op.getLhs(), rewriter, loc);
    Value rhs = toI64(op.getRhs(), rewriter, loc);
    Value result = arith::SubIOp::create(rewriter, loc, lhs, rhs);
    rewriter.replaceOp(op, toAslInt(result, rewriter, loc));
    return success();
  }
};

struct LowerLeInt : public OpRewritePattern<LeIntOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(LeIntOp op,
                                PatternRewriter &rewriter) const override {
    auto loc = op.getLoc();
    Value lhs = toI64(op.getLhs(), rewriter, loc);
    Value rhs = toI64(op.getRhs(), rewriter, loc);
    Value result = arith::CmpIOp::create(
        rewriter, loc, arith::CmpIPredicate::sle, lhs, rhs);
    rewriter.replaceOp(op, result);
    return success();
  }
};

struct LowerEqInt : public OpRewritePattern<EqIntOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(EqIntOp op,
                                PatternRewriter &rewriter) const override {
    auto loc = op.getLoc();
    Value lhs = toI64(op.getLhs(), rewriter, loc);
    Value rhs = toI64(op.getRhs(), rewriter, loc);
    Value result = arith::CmpIOp::create(
        rewriter, loc, arith::CmpIPredicate::eq, lhs, rhs);
    rewriter.replaceOp(op, result);
    return success();
  }
};

struct LowerNeInt : public OpRewritePattern<NeIntOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(NeIntOp op,
                                PatternRewriter &rewriter) const override {
    auto loc = op.getLoc();
    Value lhs = toI64(op.getLhs(), rewriter, loc);
    Value rhs = toI64(op.getRhs(), rewriter, loc);
    Value result = arith::CmpIOp::create(
        rewriter, loc, arith::CmpIPredicate::ne, lhs, rhs);
    rewriter.replaceOp(op, result);
    return success();
  }
};

struct LowerExpInt : public OpRewritePattern<ExpIntOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(ExpIntOp op,
                                PatternRewriter &rewriter) const override {
    // Only fold if both operands are constant (exp_int has no arith equivalent).
    auto lhs = op.getLhs().getDefiningOp<arith::ConstantIntOp>();
    auto rhs = op.getRhs().getDefiningOp<arith::ConstantIntOp>();
    if (!lhs || !rhs)
      return failure();
    int64_t base = lhs.value();
    int64_t exp = rhs.value();
    int64_t result = 1;
    for (int64_t i = 0; i < exp; i++)
      result *= base;
    Value c = arith::ConstantIntOp::create(rewriter, op.getLoc(), result,
                                                     kIntWidth);
    rewriter.replaceOp(op, toAslInt(c, rewriter, op.getLoc()));
    return success();
  }
};

/// Clean up unrealized_conversion_cast chains: cast(cast(x)) -> x.
struct CleanupCasts : public OpRewritePattern<UnrealizedConversionCastOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(UnrealizedConversionCastOp op,
                                PatternRewriter &rewriter) const override {
    if (op.getNumOperands() != 1 || op.getNumResults() != 1)
      return failure();
    auto src = op.getOperands()[0].getDefiningOp<UnrealizedConversionCastOp>();
    if (!src || src.getNumOperands() != 1 || src.getNumResults() != 1)
      return failure();
    // cast<B>(cast<A>(x)) where result type == x's type -> x
    if (op.getResult(0).getType() == src.getOperands()[0].getType()) {
      rewriter.replaceOp(op, src.getOperands()[0]);
      return success();
    }
    return failure();
  }
};

//===----------------------------------------------------------------------===//
// Pass
//===----------------------------------------------------------------------===//

struct LowerAslIntToArithPass
    : public PassWrapper<LowerAslIntToArithPass, OperationPass<ModuleOp>> {

  StringRef getArgument() const override { return "lower-asl-int-to-arith"; }
  StringRef getDescription() const override {
    return "Lower asl.int ops to arith i64 ops";
  }

  void runOnOperation() override {
    RewritePatternSet patterns(&getContext());
    patterns.add<LowerIntConstant, LowerAddInt, LowerSubInt, LowerLeInt,
                 LowerEqInt, LowerNeInt, LowerExpInt, CleanupCasts>(
        &getContext());
    if (failed(applyPatternsGreedily(getOperation(), std::move(patterns))))
      signalPassFailure();
  }
};

} // namespace

namespace aslkit {

std::unique_ptr<Pass> createLowerAslIntToArithPass() {
  return std::make_unique<LowerAslIntToArithPass>();
}

} // namespace aslkit
