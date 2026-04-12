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

// Enumerate the discrete values in a constraint set. Returns false if the
// total count exceeds maxValues or if any range is too wide.
static bool enumerateConstraintValues(IntType intTy, unsigned maxValues,
                                      SmallVectorImpl<int64_t> &values) {
  ArrayRef<int64_t> bounds = intTy.getConstraintBounds();
  if (bounds.empty())
    return false;
  for (unsigned i = 0; i < bounds.size(); i += 2) {
    int64_t lo = bounds[i];
    int64_t hi = bounds[i + 1];
    for (int64_t v = lo; v <= hi; ++v) {
      values.push_back(v);
      if (values.size() > maxValues)
        return false;
    }
  }
  return !values.empty();
}

// Build a nested scf.if chain that compares the AP value against each
// possible constant and yields the corresponding arith.constant index.
// For values [v0, v1, v2]:
//   %eq0 = ap.cmpi eq, %n, %c_v0
//   %idx = scf.if %eq0 -> index {
//     yield v0
//   } else {
//     %eq1 = ap.cmpi eq, %n, %c_v1
//     scf.if %eq1 -> index {
//       yield v1
//     } else {
//       yield v2   // last value, no comparison needed
//     }
//   }
static Value buildIfChain(OpBuilder &builder, Location loc, Value apVal,
                           ArrayRef<int64_t> values, Type apTy) {
  assert(!values.empty());
  if (values.size() == 1) {
    return arith::ConstantOp::create(builder, loc,
                                     builder.getIndexAttr(values[0]));
  }

  int64_t headVal = values[0];
  ArrayRef<int64_t> tail = values.drop_front();

  // Build: ap.cmpi eq, %apVal, <headVal>
  unsigned bitWidth = APInt(64, headVal, true).getSignificantBits();
  if (bitWidth == 0)
    bitWidth = 1;
  auto constAttr = IntegerAttr::get(IntegerType::get(builder.getContext(),
                                                     bitWidth),
                                    APInt(bitWidth, headVal, true));
  Value cmpConst = ConstantOp::create(builder, loc, apTy, constAttr);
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
        Value rest = buildIfChain(b, loc, apVal, tail, apTy);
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
    auto intTy = dyn_cast<IntType>(op.getInput().getType());
    if (!intTy)
      return;
    SmallVector<int64_t> values;
    if (enumerateConstraintValues(intTy, maxValues, values))
      toExpand.push_back(op);
  });

  for (auto op : toExpand) {
    auto intTy = cast<IntType>(op.getInput().getType());
    SmallVector<int64_t> values;
    enumerateConstraintValues(intTy, maxValues, values);

    OpBuilder builder(op);
    Value result = buildIfChain(builder, op.getLoc(), op.getInput(),
                                values, intTy);
    op.getResult().replaceAllUsesWith(result);
    op.erase();
  }
}
