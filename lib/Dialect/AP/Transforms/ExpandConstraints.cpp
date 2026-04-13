#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APPasses.h"
#include "slkit/Dialect/AP/APUtils.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/Dialect/SCF/IR/SCF.h"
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
}
