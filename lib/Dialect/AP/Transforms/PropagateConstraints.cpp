#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APPasses.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/Dialect/Func/IR/FuncOps.h"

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
  auto intTy = lo.getType();
  for (unsigned i = 1; i < allLo.size(); ++i) {
    lo = MinIOp::create(builder, loc, intTy, lo, allLo[i]);
    hi = MaxIOp::create(builder, loc, intTy, hi, allHi[i]);
  }
  return Bounds{lo, hi};
}

// Get the width constraint from a !ap.bits value.
// Returns the width index value if the value is defined by a BitsConstrainOp.
static std::optional<Value> getWidthConstraint(Value val) {
  auto constrainOp = val.getDefiningOp<BitsConstrainOp>();
  if (!constrainOp)
    return std::nullopt;
  return constrainOp.getWidth();
}

// Try to extract a constant int64_t from an index-typed SSA value.
static std::optional<int64_t> getConstantIndex(Value val) {
  if (auto cst = val.getDefiningOp<arith::ConstantIndexOp>())
    return cst.value();
  return std::nullopt;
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

// Helper to create an arith.constant of index type.
static Value indexCst(OpBuilder &builder, Location loc, int64_t val) {
  return arith::ConstantIndexOp::create(builder, loc, val);
}

// Helper to insert an ap.constrain with a single [lo, hi] range.
static Value insertConstrain(OpBuilder &builder, Location loc,
                              Value input, Value lo, Value hi) {
  return ConstrainOp::create(builder, loc, input.getType(), input,
                              ValueRange{}, ValueRange{lo, hi});
}

// Helper to insert an ap.bits.constrain with a given width.
static Value insertBitsConstrain(OpBuilder &builder, Location loc,
                                  Value input, Value width) {
  return BitsConstrainOp::create(builder, loc, input.getType(), input, width);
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
  auto intTy = p0.getType();
  Value lo = MinIOp::create(builder, loc, intTy,
                             MinIOp::create(builder, loc, intTy, p0, p1),
                             MinIOp::create(builder, loc, intTy, p2, p3));
  Value hi = MaxIOp::create(builder, loc, intTy,
                             MaxIOp::create(builder, loc, intTy, p0, p1),
                             MaxIOp::create(builder, loc, intTy, p2, p3));
  return {lo, hi};
}

// Returns true if the result is already consumed by a constraint of the
// appropriate type.
static bool hasExistingConstraint(Value result) {
  for (auto &use : result.getUses()) {
    if (isa<ConstrainOp, BitsConstrainOp>(use.getOwner()))
      return true;
  }
  return false;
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
    // Skip constraint ops themselves.
    if (isa<ConstrainOp, BitsConstrainOp>(op))
      return;

    if (op->getNumResults() != 1)
      return;

    Value result = op->getResult(0);
    Type resultType = result.getType();

    // Integer range propagation.
    if (isa<IntType>(resultType)) {
      OpBuilder builder(op->getBlock(), std::next(op->getIterator()));
      Location loc = op->getLoc();

      if (hasExistingConstraint(result))
        return;

      std::optional<Bounds> outputBounds;

      // Constants: trivially constrained to their own value.
      if (auto constOp = dyn_cast<ConstantOp>(op)) {
        Value self = constOp.getResult();
        outputBounds = Bounds{self, self};
      }
      auto intTy = resultType;
      // Binary integer ops.
      if (auto addi = dyn_cast<AddIOp>(op)) {
        auto a = getConstraint(addi.getLhs(), builder, loc);
        auto b = getConstraint(addi.getRhs(), builder, loc);
        if (a && b)
          outputBounds = Bounds{AddIOp::create(builder, loc, intTy, a->lo, b->lo),
                                AddIOp::create(builder, loc, intTy, a->hi, b->hi)};
      } else if (auto subi = dyn_cast<SubIOp>(op)) {
        auto a = getConstraint(subi.getLhs(), builder, loc);
        auto b = getConstraint(subi.getRhs(), builder, loc);
        if (a && b)
          outputBounds = Bounds{SubIOp::create(builder, loc, intTy, a->lo, b->hi),
                                SubIOp::create(builder, loc, intTy, a->hi, b->lo)};
      } else if (auto muli = dyn_cast<MulIOp>(op)) {
        auto a = getConstraint(muli.getLhs(), builder, loc);
        auto b = getConstraint(muli.getRhs(), builder, loc);
        if (a && b)
          outputBounds = fourCorners(builder, loc, *a, *b,
              [&](OpBuilder &b, Location l, Value x, Value y) -> Value {
                return MulIOp::create(b, l, intTy, x, y);
              });
      } else if (auto divi = dyn_cast<DivIOp>(op)) {
        auto a = getConstraint(divi.getLhs(), builder, loc);
        auto b = getConstraint(divi.getRhs(), builder, loc);
        if (a && b)
          outputBounds = fourCorners(builder, loc, *a, *b,
              [&](OpBuilder &b, Location l, Value x, Value y) -> Value {
                return DivIOp::create(b, l, intTy, x, y);
              });
      } else if (auto fdivi = dyn_cast<FloorDivIOp>(op)) {
        auto a = getConstraint(fdivi.getLhs(), builder, loc);
        auto b = getConstraint(fdivi.getRhs(), builder, loc);
        if (a && b)
          outputBounds = fourCorners(builder, loc, *a, *b,
              [&](OpBuilder &b, Location l, Value x, Value y) -> Value {
                return FloorDivIOp::create(b, l, intTy, x, y);
              });
      } else if (auto cdivi = dyn_cast<CeilDivIOp>(op)) {
        auto a = getConstraint(cdivi.getLhs(), builder, loc);
        auto b = getConstraint(cdivi.getRhs(), builder, loc);
        if (a && b)
          outputBounds = fourCorners(builder, loc, *a, *b,
              [&](OpBuilder &b, Location l, Value x, Value y) -> Value {
                return CeilDivIOp::create(b, l, intTy, x, y);
              });
      } else if (isa<ModIOp>(op)) {
        auto b = getConstraint(op->getOperand(1), builder, loc);
        if (b) {
          Value zero = cst(builder, loc, 0);
          Value one = cst(builder, loc, 1);
          outputBounds = Bounds{zero,
                                SubIOp::create(builder, loc, intTy, b->hi, one)};
        }
      } else if (isa<RemIOp>(op)) {
        auto b = getConstraint(op->getOperand(1), builder, loc);
        if (b) {
          Value one = cst(builder, loc, 1);
          Value maxMag = SubIOp::create(builder, loc, intTy, b->hi, one);
          outputBounds = Bounds{NegIOp::create(builder, loc, intTy, maxMag), maxMag};
        }
      } else if (auto mini = dyn_cast<MinIOp>(op)) {
        auto a = getConstraint(mini.getLhs(), builder, loc);
        auto b = getConstraint(mini.getRhs(), builder, loc);
        if (a && b)
          outputBounds = Bounds{MinIOp::create(builder, loc, intTy, a->lo, b->lo),
                                MinIOp::create(builder, loc, intTy, a->hi, b->hi)};
      } else if (auto maxi = dyn_cast<MaxIOp>(op)) {
        auto a = getConstraint(maxi.getLhs(), builder, loc);
        auto b = getConstraint(maxi.getRhs(), builder, loc);
        if (a && b)
          outputBounds = Bounds{MaxIOp::create(builder, loc, intTy, a->lo, b->lo),
                                MaxIOp::create(builder, loc, intTy, a->hi, b->hi)};
      }
      // Unary ops.
      else if (auto negi = dyn_cast<NegIOp>(op)) {
        auto a = getConstraint(negi.getInput(), builder, loc);
        if (a)
          outputBounds = Bounds{NegIOp::create(builder, loc, intTy, a->hi),
                                NegIOp::create(builder, loc, intTy, a->lo)};
      } else if (auto absi = dyn_cast<AbsIOp>(op)) {
        auto a = getConstraint(absi.getInput(), builder, loc);
        if (a) {
          Value zero = cst(builder, loc, 0);
          Value negLo = NegIOp::create(builder, loc, intTy, a->lo);
          outputBounds = Bounds{zero,
                                MaxIOp::create(builder, loc, intTy, negLo, a->hi)};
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
      // Bitvector-to-integer conversions.
      else if (isa<BitsToUintOp>(op)) {
        auto w = getWidthConstraint(op->getOperand(0));
        if (w) {
          auto cw = getConstantIndex(*w);
          if (cw && *cw > 0 && *cw < 64) {
            int64_t hi = static_cast<int64_t>((1ULL << *cw) - 1);
            outputBounds =
                Bounds{cst(builder, loc, 0), cst(builder, loc, hi)};
          }
        }
      } else if (isa<BitsToSintOp>(op)) {
        auto w = getWidthConstraint(op->getOperand(0));
        if (w) {
          auto cw = getConstantIndex(*w);
          if (cw && *cw > 0 && *cw < 64) {
            int64_t lo = -static_cast<int64_t>(1ULL << (*cw - 1));
            int64_t hi = static_cast<int64_t>((1ULL << (*cw - 1)) - 1);
            outputBounds =
                Bounds{cst(builder, loc, lo), cst(builder, loc, hi)};
          }
        }
      }

      if (outputBounds) {
        Value constrained = insertConstrain(builder, loc, result,
                                            outputBounds->lo, outputBounds->hi);
        result.replaceAllUsesExcept(constrained,
                                    constrained.getDefiningOp());
      }
      return;
    }

    // Bitvector width propagation.
    if (isa<BitsType>(resultType)) {
      OpBuilder builder(op->getBlock(), std::next(op->getIterator()));
      Location loc = op->getLoc();

      if (hasExistingConstraint(result))
        return;

      std::optional<Value> outputWidth;

      // Bitvector constants: width is known from the attribute.
      if (auto bitsConst = dyn_cast<BitsConstantOp>(op)) {
        outputWidth =
            indexCst(builder, loc, bitsConst.getValue().getBitWidth());
      }
      // Same-width binary ops: both operands share width W, output is W.
      // Try both operands since the op requires same width.
      if (isa<BitsAddOp, BitsSubOp, BitsMulOp, BitsDivUOp, BitsDivSOp,
              BitsModUOp, BitsModSOp, BitsAndOp, BitsOrOp, BitsXorOp>(op)) {
        auto w = getWidthConstraint(op->getOperand(0));
        if (!w)
          w = getWidthConstraint(op->getOperand(1));
        if (w)
          outputWidth = *w;
      }
      // Width-preserving ops: output width = first operand width.
      // Covers unary (not, reverse), shifts (shl, lshr, ashr), and inject.
      else if (isa<BitsNotOp, BitsReverseOp, BitsShlOp, BitsLShrOp,
                   BitsAShrOp, BitsInjectOp>(op)) {
        auto w = getWidthConstraint(op->getOperand(0));
        if (w)
          outputWidth = *w;
      }
      // Extract: output width is the length operand.
      else if (auto extract = dyn_cast<BitsExtractOp>(op)) {
        outputWidth = extract.getLength();
      }
      // Concat: output width is sum of input widths.
      else if (auto concat = dyn_cast<BitsConcatOp>(op)) {
        SmallVector<Value> widths;
        bool allConstrained = true;
        for (Value input : concat.getInputs()) {
          auto w = getWidthConstraint(input);
          if (!w) {
            allConstrained = false;
            break;
          }
          widths.push_back(*w);
        }
        if (allConstrained && !widths.empty()) {
          Value sum = widths[0];
          for (unsigned i = 1; i < widths.size(); ++i)
            sum = arith::AddIOp::create(builder, loc, sum, widths[i]);
          outputWidth = sum;
        }
      }
      // Replicate: output width is W * count.
      else if (auto replicate = dyn_cast<BitsReplicateOp>(op)) {
        auto w = getWidthConstraint(replicate.getBv());
        if (w)
          outputWidth =
              arith::MulIOp::create(builder, loc, *w, replicate.getCount());
      }
      // Size changes: output width is the target width operand.
      else if (auto zext = dyn_cast<BitsZextOp>(op)) {
        outputWidth = zext.getWidth();
      } else if (auto sext = dyn_cast<BitsSextOp>(op)) {
        outputWidth = sext.getWidth();
      } else if (auto trunc = dyn_cast<BitsTruncOp>(op)) {
        outputWidth = trunc.getWidth();
      }
      // Construction: output width is the width operand.
      else if (auto zeros = dyn_cast<BitsZerosOp>(op)) {
        outputWidth = zeros.getWidth();
      } else if (auto ones = dyn_cast<BitsOnesOp>(op)) {
        outputWidth = ones.getWidth();
      }
      // From static: output width is N from the iN input type.
      else if (auto fromStatic = dyn_cast<BitsFromStaticOp>(op)) {
        auto inputTy = cast<IntegerType>(fromStatic.getInput().getType());
        outputWidth = indexCst(builder, loc, inputTy.getWidth());
      }
      // From int: output width is the width operand.
      else if (auto fromInt = dyn_cast<BitsFromIntOp>(op)) {
        outputWidth = fromInt.getWidth();
      }
      // Arbitrary: output width is the width operand.
      else if (auto arbitrary = dyn_cast<BitsArbitraryOp>(op)) {
        outputWidth = arbitrary.getWidth();
      }

      if (outputWidth) {
        Value constrained =
            insertBitsConstrain(builder, loc, result, *outputWidth);
        result.replaceAllUsesExcept(constrained,
                                    constrained.getDefiningOp());
      }
    }
  });
}
