#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APPasses.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "llvm/ADT/DenseMap.h"

using namespace mlir;
using namespace slkit::ap;

namespace slkit {
namespace ap {
#define GEN_PASS_DEF_APPROPAGATECONSTRAINTS
#include "slkit/Dialect/AP/Passes.h.inc"
} // namespace ap
} // namespace slkit

namespace {

// A bounding range [lo, hi] as SSA values.
struct Bounds {
  Value lo, hi;
};

// Look through an ap.constrain op to find the bounding box of its constraints.
// Returns std::nullopt if the value has no constraint.
static std::optional<Bounds> getConstraint(Value val, OpBuilder &builder,
                                           Location loc) {
  auto constrainOp = val.getDefiningOp<ConstrainOp>();
  if (!constrainOp)
    return std::nullopt;

  // Collect all lo/hi values from exact values and ranges.
  SmallVector<Value> allLo, allHi;
  for (Value v : constrainOp.getExactValues()) {
    allLo.push_back(v);
    allHi.push_back(v);
  }
  auto rangeBounds = constrainOp.getRangeBounds();
  for (unsigned i = 0; i < rangeBounds.size(); i += 2) {
    allLo.push_back(rangeBounds[i]);
    allHi.push_back(rangeBounds[i + 1]);
  }

  if (allLo.empty())
    return std::nullopt;

  // Compute bounding box: min of all lo, max of all hi.
  Value lo = allLo[0], hi = allHi[0];
  for (unsigned i = 1; i < allLo.size(); ++i) {
    lo = MinIOp::create(builder, loc, lo, allLo[i]);
    hi = MaxIOp::create(builder, loc, hi, allHi[i]);
  }
  return Bounds{lo, hi};
}

// Helper to create an ap.constant.
static Value cst(OpBuilder &builder, Location loc, int64_t val) {
  unsigned bits = APInt(64, val, true).getSignificantBits();
  if (bits == 0)
    bits = 1;
  auto attr = IntegerAttr::get(IntegerType::get(builder.getContext(), bits),
                               APInt(bits, val, true));
  return ConstantOp::create(builder, loc,
                            IntType::get(builder.getContext()), attr);
}

// Helper to insert an ap.constrain with a single [lo, hi] range.
static Value insertConstrain(OpBuilder &builder, Location loc,
                              Value input, Value lo, Value hi) {
  return ConstrainOp::create(builder, loc, input.getType(), input,
                              ValueRange{}, ValueRange{lo, hi});
}

// Compute the four corner products and return [min, max].
static Bounds fourCorners(OpBuilder &builder, Location loc,
                           Bounds a, Bounds b,
                           function_ref<Value(OpBuilder &, Location,
                                              Value, Value)> binop) {
  Value p0 = binop(builder, loc, a.lo, b.lo);
  Value p1 = binop(builder, loc, a.lo, b.hi);
  Value p2 = binop(builder, loc, a.hi, b.lo);
  Value p3 = binop(builder, loc, a.hi, b.hi);
  Value lo = MinIOp::create(builder, loc,
                             MinIOp::create(builder, loc, p0, p1),
                             MinIOp::create(builder, loc, p2, p3));
  Value hi = MaxIOp::create(builder, loc,
                             MaxIOp::create(builder, loc, p0, p1),
                             MaxIOp::create(builder, loc, p2, p3));
  return {lo, hi};
}

struct PropagateConstraintsPass
    : public slkit::ap::impl::APPropagateConstraintsBase<
          PropagateConstraintsPass> {
  using Base::Base;
  void runOnOperation() override;
};

} // namespace

void PropagateConstraintsPass::runOnOperation() {
  auto func = getOperation();

  // Walk ops in dominance order.
  func.walk([&](Operation *op) {
    // Skip ops that already produce a constrained value.
    if (isa<ConstrainOp>(op))
      return;

    // Only handle ops with a single !ap.int result.
    if (op->getNumResults() != 1 ||
        !isa<IntType>(op->getResult(0).getType()))
      return;

    OpBuilder builder(op->getBlock(), std::next(op->getIterator()));
    Location loc = op->getLoc();
    Value result = op->getResult(0);

    // Skip if the result is already consumed by a constrain.
    for (auto &use : result.getUses()) {
      if (isa<ConstrainOp>(use.getOwner()))
        return;
    }

    std::optional<Bounds> outputBounds;

    // Binary integer ops.
    if (auto addi = dyn_cast<AddIOp>(op)) {
      auto a = getConstraint(addi.getLhs(), builder, loc);
      auto b = getConstraint(addi.getRhs(), builder, loc);
      if (a && b)
        outputBounds = Bounds{AddIOp::create(builder, loc, a->lo, b->lo),
                              AddIOp::create(builder, loc, a->hi, b->hi)};
    } else if (auto subi = dyn_cast<SubIOp>(op)) {
      auto a = getConstraint(subi.getLhs(), builder, loc);
      auto b = getConstraint(subi.getRhs(), builder, loc);
      if (a && b)
        outputBounds = Bounds{SubIOp::create(builder, loc, a->lo, b->hi),
                              SubIOp::create(builder, loc, a->hi, b->lo)};
    } else if (auto muli = dyn_cast<MulIOp>(op)) {
      auto a = getConstraint(muli.getLhs(), builder, loc);
      auto b = getConstraint(muli.getRhs(), builder, loc);
      if (a && b)
        outputBounds = fourCorners(builder, loc, *a, *b,
            [](OpBuilder &b, Location l, Value x, Value y) -> Value {
              return MulIOp::create(b, l, x, y);
            });
    } else if (auto divi = dyn_cast<DivIOp>(op)) {
      auto a = getConstraint(divi.getLhs(), builder, loc);
      auto b = getConstraint(divi.getRhs(), builder, loc);
      if (a && b)
        outputBounds = fourCorners(builder, loc, *a, *b,
            [](OpBuilder &b, Location l, Value x, Value y) -> Value {
              return DivIOp::create(b, l, x, y);
            });
    } else if (auto fdivi = dyn_cast<FloorDivIOp>(op)) {
      auto a = getConstraint(fdivi.getLhs(), builder, loc);
      auto b = getConstraint(fdivi.getRhs(), builder, loc);
      if (a && b)
        outputBounds = fourCorners(builder, loc, *a, *b,
            [](OpBuilder &b, Location l, Value x, Value y) -> Value {
              return FloorDivIOp::create(b, l, x, y);
            });
    } else if (auto cdivi = dyn_cast<CeilDivIOp>(op)) {
      auto a = getConstraint(cdivi.getLhs(), builder, loc);
      auto b = getConstraint(cdivi.getRhs(), builder, loc);
      if (a && b)
        outputBounds = fourCorners(builder, loc, *a, *b,
            [](OpBuilder &b, Location l, Value x, Value y) -> Value {
              return CeilDivIOp::create(b, l, x, y);
            });
    } else if (isa<ModIOp>(op)) {
      auto b = getConstraint(op->getOperand(1), builder, loc);
      if (b) {
        Value zero = cst(builder, loc, 0);
        Value one = cst(builder, loc, 1);
        outputBounds = Bounds{zero,
                              SubIOp::create(builder, loc, b->hi, one)};
      }
    } else if (isa<RemIOp>(op)) {
      auto b = getConstraint(op->getOperand(1), builder, loc);
      if (b) {
        Value one = cst(builder, loc, 1);
        Value maxMag = SubIOp::create(builder, loc, b->hi, one);
        outputBounds = Bounds{NegIOp::create(builder, loc, maxMag), maxMag};
      }
    } else if (auto mini = dyn_cast<MinIOp>(op)) {
      auto a = getConstraint(mini.getLhs(), builder, loc);
      auto b = getConstraint(mini.getRhs(), builder, loc);
      if (a && b)
        outputBounds = Bounds{MinIOp::create(builder, loc, a->lo, b->lo),
                              MinIOp::create(builder, loc, a->hi, b->hi)};
    } else if (auto maxi = dyn_cast<MaxIOp>(op)) {
      auto a = getConstraint(maxi.getLhs(), builder, loc);
      auto b = getConstraint(maxi.getRhs(), builder, loc);
      if (a && b)
        outputBounds = Bounds{MaxIOp::create(builder, loc, a->lo, b->lo),
                              MaxIOp::create(builder, loc, a->hi, b->hi)};
    }
    // Unary ops.
    else if (auto negi = dyn_cast<NegIOp>(op)) {
      auto a = getConstraint(negi.getInput(), builder, loc);
      if (a)
        outputBounds = Bounds{NegIOp::create(builder, loc, a->hi),
                              NegIOp::create(builder, loc, a->lo)};
    } else if (auto absi = dyn_cast<AbsIOp>(op)) {
      auto a = getConstraint(absi.getInput(), builder, loc);
      if (a) {
        Value zero = cst(builder, loc, 0);
        Value negLo = NegIOp::create(builder, loc, a->lo);
        outputBounds = Bounds{zero,
                              MaxIOp::create(builder, loc, negLo, a->hi)};
      }
    }
    // Conversions.
    else if (auto extsi = dyn_cast<ExtSIOp>(op)) {
      auto inputTy = cast<IntegerType>(extsi.getInput().getType());
      unsigned w = inputTy.getWidth();
      int64_t lo = -(1LL << (w - 1));
      int64_t hi = (1LL << (w - 1)) - 1;
      outputBounds = Bounds{cst(builder, loc, lo), cst(builder, loc, hi)};
    } else if (auto extui = dyn_cast<ExtUIOp>(op)) {
      auto inputTy = cast<IntegerType>(extui.getInput().getType());
      unsigned w = inputTy.getWidth();
      int64_t hi = (1LL << w) - 1;
      outputBounds = Bounds{cst(builder, loc, 0), cst(builder, loc, hi)};
    }

    if (outputBounds) {
      Value constrained = insertConstrain(builder, loc, result,
                                          outputBounds->lo, outputBounds->hi);
      result.replaceAllUsesExcept(constrained,
                                  constrained.getDefiningOp());
    }
  });
}
