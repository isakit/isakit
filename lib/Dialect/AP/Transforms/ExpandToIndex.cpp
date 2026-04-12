#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APPasses.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
#include "llvm/ADT/SmallVector.h"

using namespace mlir;
using namespace slkit::ap;

namespace slkit {
namespace ap {
#define GEN_PASS_DEF_APEXPANDTOINDEX
#include "slkit/Dialect/AP/Passes.h.inc"
} // namespace ap
} // namespace slkit

namespace {

// Try to extract a constant int64_t from an ap.constant op.
static std::optional<int64_t> getConstantInt(Value v) {
  auto constOp = v.getDefiningOp<ConstantOp>();
  if (!constOp)
    return std::nullopt;
  APInt val = constOp.getValue();
  if (val.getSignificantBits() > 64)
    return std::nullopt;
  return val.getSExtValue();
}

// Enumerate the discrete values from an ap.constrain op. Returns false if
// the total count exceeds maxValues or if any range bound is non-constant.
static bool enumerateConstrainValues(ConstrainOp constrainOp,
                                     unsigned maxValues,
                                     SmallVectorImpl<int64_t> &values) {
  // Exact values.
  for (Value v : constrainOp.getExactValues()) {
    auto c = getConstantInt(v);
    if (!c)
      return false;
    values.push_back(*c);
    if (values.size() > maxValues)
      return false;
  }
  // Ranges.
  auto rangeBounds = constrainOp.getRangeBounds();
  for (unsigned i = 0; i < rangeBounds.size(); i += 2) {
    auto lo = getConstantInt(rangeBounds[i]);
    auto hi = getConstantInt(rangeBounds[i + 1]);
    if (!lo || !hi)
      return false;
    for (int64_t v = *lo; v <= *hi; ++v) {
      values.push_back(v);
      if (values.size() > maxValues)
        return false;
    }
  }
  return !values.empty();
}

// Build a nested scf.if chain that compares the AP value against each
// possible constant and yields the corresponding arith.constant index.
static Value buildIfChain(OpBuilder &builder, Location loc, Value apVal,
                           ArrayRef<int64_t> values) {
  assert(!values.empty());
  if (values.size() == 1) {
    return arith::ConstantOp::create(builder, loc,
                                     builder.getIndexAttr(values[0]));
  }

  int64_t headVal = values[0];
  ArrayRef<int64_t> tail = values.drop_front();

  unsigned bitWidth = APInt(64, headVal, true).getSignificantBits();
  if (bitWidth == 0)
    bitWidth = 1;
  auto constAttr = IntegerAttr::get(IntegerType::get(builder.getContext(),
                                                     bitWidth),
                                    APInt(bitWidth, headVal, true));
  Value cmpConst = ConstantOp::create(builder, loc, apVal.getType(),
                                      constAttr);
  Value eq = CmpIOp::create(builder, loc, builder.getI1Type(),
                             Predicate::EQ, apVal, cmpConst);

  auto ifOp = scf::IfOp::create(
      builder, loc, eq,
      [&](OpBuilder &b, Location loc) {
        Value idx = arith::ConstantOp::create(b, loc,
                                              b.getIndexAttr(headVal));
        scf::YieldOp::create(b, loc, idx);
      },
      [&](OpBuilder &b, Location loc) {
        Value rest = buildIfChain(b, loc, apVal, tail);
        scf::YieldOp::create(b, loc, rest);
      });

  return ifOp.getResult(0);
}

struct ExpandToIndexPass
    : public slkit::ap::impl::APExpandToIndexBase<ExpandToIndexPass> {
  using Base::Base;
  void runOnOperation() override;
};

} // namespace

void ExpandToIndexPass::runOnOperation() {
  auto func = getOperation();

  SmallVector<ToIndexOp> toExpand;
  func.walk([&](ToIndexOp op) {
    // Look for ap.constrain on the input.
    auto constrainOp = op.getInput().getDefiningOp<ConstrainOp>();
    if (!constrainOp)
      return;
    SmallVector<int64_t> values;
    if (enumerateConstrainValues(constrainOp, maxValues, values))
      toExpand.push_back(op);
  });

  for (auto op : toExpand) {
    auto constrainOp = op.getInput().getDefiningOp<ConstrainOp>();
    SmallVector<int64_t> values;
    enumerateConstrainValues(constrainOp, maxValues, values);

    OpBuilder builder(op);
    Value result = buildIfChain(builder, op.getLoc(),
                                constrainOp.getInput(), values);
    op.getResult().replaceAllUsesWith(result);
    op.erase();
  }
}
