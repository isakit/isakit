//===- ASLOps.cpp - ASL operation implementations -------------------------===//
//
// This file implements the operations for the ASL dialect.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLAttributes.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/BuiltinAttributes.h"
#include "mlir/IR/BuiltinTypes.h"
#include "mlir/Interfaces/FunctionImplementation.h"
#include "mlir/IR/OpImplementation.h"
#include "mlir/IR/PatternMatch.h"
#include "mlir/Interfaces/MemorySlotInterfaces.h"
#include "llvm/ADT/SmallString.h"

using namespace mlir;
using namespace aslkit::asl;

//===----------------------------------------------------------------------===//
// TableGen operation definitions
//===----------------------------------------------------------------------===//

#define GET_OP_CLASSES
#include "aslkit/Dialect/ASL/ASL.cpp.inc"

//===----------------------------------------------------------------------===//
// IntConstantOp
//===----------------------------------------------------------------------===//

void IntConstantOp::print(OpAsmPrinter &p) {
  p << " ";
  p.printAttributeWithoutType(getValueAttr());
}

ParseResult IntConstantOp::parse(OpAsmParser &parser, OperationState &result) {
  result.addTypes(IntType::get(parser.getContext()));
  // Arbitrary precision: keep 64-bit minimum width.
  auto loc = parser.getCurrentLocation();
  APInt intValue;
  auto intResult = parser.parseOptionalInteger(intValue);
  if (!intResult.has_value() || failed(*intResult))
    return parser.emitError(loc, "expected integer value");
  unsigned width = std::max(intValue.getBitWidth(), 64u);
  if (width > intValue.getBitWidth())
    intValue = intValue.sext(width);
  auto intType = parser.getBuilder().getIntegerType(width);
  result.addAttribute("value",
                      parser.getBuilder().getIntegerAttr(intType, intValue));
  return success();
}

OpFoldResult IntConstantOp::fold(FoldAdaptor adaptor) {
  return getValueAttr();
}

//===----------------------------------------------------------------------===//
// StringConstantOp fold
//===----------------------------------------------------------------------===//

OpFoldResult StringConstantOp::fold(FoldAdaptor adaptor) {
  return getValueAttr();
}

//===----------------------------------------------------------------------===//
// RealConstantOp
//===----------------------------------------------------------------------===//

void RealConstantOp::print(OpAsmPrinter &p) {
  auto attr = getValueAttr();
  p << " ";
  // Print numerator as signed.
  llvm::SmallString<32> numStr;
  attr.getNumerator().toStringSigned(numStr);
  p << numStr;
  // Print denominator if not 1.
  APInt one(attr.getDenominator().getBitWidth(), 1);
  if (attr.getDenominator() != one) {
    p << " / ";
    llvm::SmallString<32> denStr;
    attr.getDenominator().toStringSigned(denStr);
    p << denStr;
  }
}

ParseResult RealConstantOp::parse(OpAsmParser &parser, OperationState &result) {
  result.addTypes(RealType::get(parser.getContext()));

  auto loc = parser.getCurrentLocation();
  APInt num;
  auto numResult = parser.parseOptionalInteger(num);
  if (!numResult.has_value() || failed(*numResult))
    return parser.emitError(loc, "expected integer numerator");

  APInt den(64, 1);
  if (succeeded(parser.parseOptionalSlash())) {
    loc = parser.getCurrentLocation();
    auto denResult = parser.parseOptionalInteger(den);
    if (!denResult.has_value() || failed(*denResult))
      return parser.emitError(loc, "expected integer denominator");
  }

  auto attr = RationalAttr::getNormalized(parser.getContext(), num, den);
  if (!attr)
    return failure();
  result.addAttribute("value", attr);
  return success();
}

OpFoldResult RealConstantOp::fold(FoldAdaptor adaptor) {
  return getValueAttr();
}

//===----------------------------------------------------------------------===//
// EnumConstantOp fold
//===----------------------------------------------------------------------===//

OpFoldResult EnumConstantOp::fold(FoldAdaptor adaptor) {
  return getValueAttr();
}

//===----------------------------------------------------------------------===//
// Integer arithmetic folds
//===----------------------------------------------------------------------===//

/// Helper: widen two APInts to the same width.
static void matchWidths(APInt &a, APInt &b) {
  unsigned w = std::max(a.getBitWidth(), b.getBitWidth());
  a = a.sext(w);
  b = b.sext(w);
}

/// Helper: create an IntegerAttr suitable for IntType results.
static IntegerAttr getIntAttr(MLIRContext *ctx, APInt value) {
  return IntegerAttr::get(IntegerType::get(ctx, value.getBitWidth()), value);
}

/// Helper: create an IntegerAttr suitable for bitvector (IntegerType) results.
static IntegerAttr getBitsAttr(MLIRContext *ctx, unsigned width, APInt value) {
  if (value.getBitWidth() != width)
    value = value.zextOrTrunc(width);
  return IntegerAttr::get(IntegerType::get(ctx, width), value);
}

OpFoldResult AddIntOp::fold(FoldAdaptor adaptor) {
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  // x + 0 -> x
  if (rhs && rhs.getValue().isZero())
    return getLhs();
  // 0 + x -> x
  if (lhs && lhs.getValue().isZero())
    return getRhs();
  if (lhs && rhs) {
    APInt l = lhs.getValue(), r = rhs.getValue();
    matchWidths(l, r);
    return getIntAttr(getContext(), l + r);
  }
  return {};
}

OpFoldResult SubIntOp::fold(FoldAdaptor adaptor) {
  // x - x -> 0
  if (getLhs() == getRhs())
    return getIntAttr(getContext(), APInt(64, 0));
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  // x - 0 -> x
  if (rhs && rhs.getValue().isZero())
    return getLhs();
  if (lhs && rhs) {
    APInt l = lhs.getValue(), r = rhs.getValue();
    matchWidths(l, r);
    return getIntAttr(getContext(), l - r);
  }
  return {};
}

OpFoldResult MulIntOp::fold(FoldAdaptor adaptor) {
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  // x * 0 -> 0
  if (rhs && rhs.getValue().isZero())
    return getIntAttr(getContext(), APInt(64, 0));
  if (lhs && lhs.getValue().isZero())
    return getIntAttr(getContext(), APInt(64, 0));
  // x * 1 -> x
  if (rhs && rhs.getValue().isOne())
    return getLhs();
  if (lhs && lhs.getValue().isOne())
    return getRhs();
  if (lhs && rhs) {
    APInt l = lhs.getValue(), r = rhs.getValue();
    matchWidths(l, r);
    return getIntAttr(getContext(), l * r);
  }
  return {};
}

OpFoldResult DivIntOp::fold(FoldAdaptor adaptor) {
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  // x / 1 -> x
  if (rhs && rhs.getValue().isOne())
    return getLhs();
  if (lhs && rhs && !rhs.getValue().isZero()) {
    APInt l = lhs.getValue(), r = rhs.getValue();
    matchWidths(l, r);
    return getIntAttr(getContext(), l.sdiv(r));
  }
  return {};
}

OpFoldResult FDivIntOp::fold(FoldAdaptor adaptor) {
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  if (rhs && rhs.getValue().isOne())
    return getLhs();
  if (lhs && rhs && !rhs.getValue().isZero()) {
    // Flooring division: round toward -infinity.
    APInt l = lhs.getValue(), r = rhs.getValue();
    matchWidths(l, r);
    APInt q = l.sdiv(r);
    APInt rem = l.srem(r);
    // Adjust: if remainder != 0 and signs differ, subtract 1.
    if (!rem.isZero() && (l.isNegative() != r.isNegative()))
      q -= 1;
    return getIntAttr(getContext(), q);
  }
  return {};
}

OpFoldResult FRemIntOp::fold(FoldAdaptor adaptor) {
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  if (lhs && rhs && !rhs.getValue().isZero()) {
    APInt l = lhs.getValue(), r = rhs.getValue();
    matchWidths(l, r);
    // Flooring remainder: a - fdiv(a,b)*b.
    APInt q = l.sdiv(r);
    APInt rem = l.srem(r);
    if (!rem.isZero() && (l.isNegative() != r.isNegative()))
      q -= 1;
    return getIntAttr(getContext(), l - q * r);
  }
  return {};
}

OpFoldResult ExpIntOp::fold(FoldAdaptor adaptor) {
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  // x ^ 0 -> 1
  if (rhs && rhs.getValue().isZero())
    return getIntAttr(getContext(), APInt(64, 1));
  // x ^ 1 -> x
  if (rhs && rhs.getValue().isOne())
    return getLhs();
  return {};
}

OpFoldResult NegIntOp::fold(FoldAdaptor adaptor) {
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  if (input)
    return getIntAttr(getContext(), -input.getValue());
  return {};
}

OpFoldResult ShlIntOp::fold(FoldAdaptor adaptor) {
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  // x << 0 -> x
  if (rhs && rhs.getValue().isZero())
    return getLhs();
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  if (lhs && rhs) {
    APInt l = lhs.getValue();
    unsigned shift = rhs.getValue().getZExtValue();
    APInt result = l.sext(l.getBitWidth() + shift).shl(shift);
    return getIntAttr(getContext(), result);
  }
  return {};
}

OpFoldResult ShrIntOp::fold(FoldAdaptor adaptor) {
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  // x >> 0 -> x
  if (rhs && rhs.getValue().isZero())
    return getLhs();
  return {};
}

//===----------------------------------------------------------------------===//
// Integer comparison folds
//===----------------------------------------------------------------------===//

OpFoldResult EqIntOp::fold(FoldAdaptor adaptor) {
  // x == x -> true
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), true);
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    APInt l = lhs.getValue(), r = rhs.getValue();
    matchWidths(l, r);
    return BoolAttr::get(getContext(), l == r);
  }
  return {};
}

OpFoldResult NeIntOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), false);
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    APInt l = lhs.getValue(), r = rhs.getValue();
    matchWidths(l, r);
    return BoolAttr::get(getContext(), l != r);
  }
  return {};
}

OpFoldResult LtIntOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), false);
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    APInt l = lhs.getValue(), r = rhs.getValue();
    matchWidths(l, r);
    return BoolAttr::get(getContext(), l.slt(r));
  }
  return {};
}

OpFoldResult LeIntOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), true);
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    APInt l = lhs.getValue(), r = rhs.getValue();
    matchWidths(l, r);
    return BoolAttr::get(getContext(), l.sle(r));
  }
  return {};
}

OpFoldResult GtIntOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), false);
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    APInt l = lhs.getValue(), r = rhs.getValue();
    matchWidths(l, r);
    return BoolAttr::get(getContext(), l.sgt(r));
  }
  return {};
}

OpFoldResult GeIntOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), true);
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    APInt l = lhs.getValue(), r = rhs.getValue();
    matchWidths(l, r);
    return BoolAttr::get(getContext(), l.sge(r));
  }
  return {};
}

//===----------------------------------------------------------------------===//
// Bitvector arithmetic folds
//===----------------------------------------------------------------------===//

OpFoldResult AddBitsOp::fold(FoldAdaptor adaptor) {
  auto intTy = dyn_cast<IntegerType>(getType());
  if (!intTy) return {};
  unsigned width = intTy.getWidth();
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  if (rhs && rhs.getValue().isZero())
    return getLhs();
  if (lhs && lhs.getValue().isZero())
    return getRhs();
  if (lhs && rhs)
    return getBitsAttr(getContext(), width, lhs.getValue() + rhs.getValue());
  return {};
}

OpFoldResult SubBitsOp::fold(FoldAdaptor adaptor) {
  auto intTy = dyn_cast<IntegerType>(getType());
  if (!intTy) return {};
  unsigned width = intTy.getWidth();
  if (getLhs() == getRhs())
    return getBitsAttr(getContext(), width, APInt::getZero(width));
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  if (rhs && rhs.getValue().isZero())
    return getLhs();
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  if (lhs && rhs)
    return getBitsAttr(getContext(), width, lhs.getValue() - rhs.getValue());
  return {};
}

OpFoldResult AndBitsOp::fold(FoldAdaptor adaptor) {
  auto intTy = dyn_cast<IntegerType>(getType());
  if (!intTy) return {};
  unsigned width = intTy.getWidth();
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  // x AND 0 -> 0
  if (rhs && rhs.getValue().isZero())
    return getBitsAttr(getContext(), width, APInt::getZero(width));
  if (lhs && lhs.getValue().isZero())
    return getBitsAttr(getContext(), width, APInt::getZero(width));
  // x AND ~0 -> x
  if (rhs && rhs.getValue().isAllOnes())
    return getLhs();
  if (lhs && lhs.getValue().isAllOnes())
    return getRhs();
  // x AND x -> x
  if (getLhs() == getRhs())
    return getLhs();
  if (lhs && rhs)
    return getBitsAttr(getContext(), width, lhs.getValue() & rhs.getValue());
  return {};
}

OpFoldResult OrBitsOp::fold(FoldAdaptor adaptor) {
  auto intTy = dyn_cast<IntegerType>(getType());
  if (!intTy) return {};
  unsigned width = intTy.getWidth();
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  // x OR 0 -> x
  if (rhs && rhs.getValue().isZero())
    return getLhs();
  if (lhs && lhs.getValue().isZero())
    return getRhs();
  // x OR ~0 -> ~0
  if (rhs && rhs.getValue().isAllOnes())
    return getBitsAttr(getContext(), width, APInt::getAllOnes(width));
  if (lhs && lhs.getValue().isAllOnes())
    return getBitsAttr(getContext(), width, APInt::getAllOnes(width));
  // x OR x -> x
  if (getLhs() == getRhs())
    return getLhs();
  if (lhs && rhs)
    return getBitsAttr(getContext(), width, lhs.getValue() | rhs.getValue());
  return {};
}

OpFoldResult XorBitsOp::fold(FoldAdaptor adaptor) {
  auto intTy = dyn_cast<IntegerType>(getType());
  if (!intTy) return {};
  unsigned width = intTy.getWidth();
  // x XOR x -> 0
  if (getLhs() == getRhs())
    return getBitsAttr(getContext(), width, APInt::getZero(width));
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  // x XOR 0 -> x
  if (rhs && rhs.getValue().isZero())
    return getLhs();
  if (lhs && lhs.getValue().isZero())
    return getRhs();
  if (lhs && rhs)
    return getBitsAttr(getContext(), width, lhs.getValue() ^ rhs.getValue());
  return {};
}

OpFoldResult NotBitsOp::fold(FoldAdaptor adaptor) {
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  if (input) {
    auto intTy = dyn_cast<IntegerType>(getType());
    if (!intTy) return {};
    unsigned width = intTy.getWidth();
    return getBitsAttr(getContext(), width, ~input.getValue());
  }
  return {};
}

//===----------------------------------------------------------------------===//
// Bitvector comparison folds
//===----------------------------------------------------------------------===//

OpFoldResult EqBitsOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), true);
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  if (lhs && rhs)
    return BoolAttr::get(getContext(), lhs.getValue() == rhs.getValue());
  return {};
}

OpFoldResult NeBitsOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), false);
  auto lhs = dyn_cast_or_null<IntegerAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<IntegerAttr>(adaptor.getRhs());
  if (lhs && rhs)
    return BoolAttr::get(getContext(), lhs.getValue() != rhs.getValue());
  return {};
}

//===----------------------------------------------------------------------===//
// Mixed bitvector-integer folds
//===----------------------------------------------------------------------===//

OpFoldResult AddBitsIntOp::fold(FoldAdaptor adaptor) {
  auto intTy = dyn_cast<IntegerType>(getType());
  if (!intTy) return {};
  unsigned width = intTy.getWidth();
  auto bv = dyn_cast_or_null<IntegerAttr>(adaptor.getBv());
  auto intVal = dyn_cast_or_null<IntegerAttr>(adaptor.getInteger());
  if (intVal && intVal.getValue().isZero())
    return getBv();
  if (bv && intVal) {
    APInt i = intVal.getValue().zextOrTrunc(width);
    return getBitsAttr(getContext(), width, bv.getValue() + i);
  }
  return {};
}

//===----------------------------------------------------------------------===//
// Slicing folds
//===----------------------------------------------------------------------===//

OpFoldResult SliceWidthOp::fold(FoldAdaptor adaptor) {
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  auto lo = dyn_cast_or_null<IntegerAttr>(adaptor.getLo());
  auto width = dyn_cast_or_null<IntegerAttr>(adaptor.getWidth());
  if (input && lo && width) {
    unsigned loVal = lo.getValue().getZExtValue();
    unsigned widthVal = width.getValue().getZExtValue();
    APInt result = input.getValue().lshr(loVal).zextOrTrunc(widthVal);
    return getBitsAttr(getContext(), widthVal, result);
  }
  return {};
}

namespace {
/// slice_width(set_slice_width(base, set_lo, set_w, val), get_lo, get_w)
///   → slice_width(base, get_lo, get_w)
/// when the ranges [set_lo, set_lo+set_w) and [get_lo, get_lo+get_w) don't
/// overlap.
///
/// Also handles the fully-contained case:
///   → slice_width(val, get_lo - set_lo, get_w)
/// when [get_lo, get_lo+get_w) is entirely within [set_lo, set_lo+set_w).
struct SliceThroughSetSlice : public OpRewritePattern<SliceWidthOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(SliceWidthOp op,
                                PatternRewriter &rewriter) const override {
    auto setOp = op.getInput().getDefiningOp<SetSliceWidthOp>();
    if (!setOp)
      return failure();

    // We need constant indices for both the set and get.
    auto setLoAttr = setOp.getLo().getDefiningOp<IntConstantOp>();
    auto setWAttr = setOp.getWidth().getDefiningOp<IntConstantOp>();
    auto getLoAttr = op.getLo().getDefiningOp<IntConstantOp>();
    auto getWAttr = op.getWidth().getDefiningOp<IntConstantOp>();
    if (!setLoAttr || !setWAttr || !getLoAttr || !getWAttr)
      return failure();

    int64_t setLo = setLoAttr.getValue().getSExtValue();
    int64_t setW = setWAttr.getValue().getSExtValue();
    int64_t getLo = getLoAttr.getValue().getSExtValue();
    int64_t getW = getWAttr.getValue().getSExtValue();

    int64_t setHi = setLo + setW;
    int64_t getHi = getLo + getW;

    // Non-overlapping: the get range doesn't touch the set range.
    if (getHi <= setLo || getLo >= setHi) {
      rewriter.replaceOpWithNewOp<SliceWidthOp>(
          op, op.getType(), setOp.getInput(), op.getLo(), op.getWidth());
      return success();
    }

    // Fully contained: the get range is entirely within the set range.
    if (getLo >= setLo && getHi <= setHi) {
      auto newLo = IntConstantOp::create(
          rewriter, op.getLoc(),
          getIntAttr(op.getContext(), APInt(64, getLo - setLo)));
      rewriter.replaceOpWithNewOp<SliceWidthOp>(
          op, op.getType(), setOp.getValue(), newLo, op.getWidth());
      return success();
    }

    return failure();
  }
};
/// Helper: try to extract a constant APInt from a Value (arith.constant or
/// asl.const.int).
static std::optional<APInt> getConstantInt(Value v) {
  if (auto constOp = v.getDefiningOp<mlir::arith::ConstantOp>())
    if (auto intAttr = dyn_cast<IntegerAttr>(constOp.getValue()))
      return intAttr.getValue();
  if (auto constOp = v.getDefiningOp<IntConstantOp>())
    return constOp.getValue();
  return std::nullopt;
}

/// Helper: try to get lo and width as constants from a SliceWidthOp.
static bool getSliceConstants(SliceWidthOp op, unsigned &lo, unsigned &width) {
  auto loAttr = op.getLo().getDefiningOp<IntConstantOp>();
  auto wAttr = op.getWidth().getDefiningOp<IntConstantOp>();
  if (!loAttr || !wAttr)
    return false;
  lo = loAttr.getValue().getZExtValue();
  width = wAttr.getValue().getZExtValue();
  return true;
}

/// slice_width(and_bits(x, const), lo, w)
///   → 0             when extracted mask bits are all zero
///   → slice(x,lo,w) when extracted mask bits are all ones
struct SliceThroughAnd : public OpRewritePattern<SliceWidthOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(SliceWidthOp op,
                                PatternRewriter &rewriter) const override {
    auto andOp = op.getInput().getDefiningOp<AndBitsOp>();
    if (!andOp)
      return failure();
    unsigned lo, width;
    if (!getSliceConstants(op, lo, width))
      return failure();

    for (Value operand : {andOp.getLhs(), andOp.getRhs()}) {
      auto mask = getConstantInt(operand);
      if (!mask)
        continue;
      APInt extracted = mask->lshr(lo).zextOrTrunc(width);
      if (extracted.isZero()) {
        rewriter.replaceOpWithNewOp<mlir::arith::ConstantOp>(
            op, op.getType(),
            IntegerAttr::get(op.getType(), APInt(width, 0)));
        return success();
      }
      if (extracted.isAllOnes()) {
        Value other = (operand == andOp.getLhs()) ? andOp.getRhs()
                                                  : andOp.getLhs();
        rewriter.replaceOpWithNewOp<SliceWidthOp>(
            op, op.getType(), other, op.getLo(), op.getWidth());
        return success();
      }
    }
    return failure();
  }
};

/// slice_width(or_bits(x, const), lo, w)
///   → slice(x,lo,w)  when extracted const bits are all zero
///   → all-ones        when extracted const bits are all ones
struct SliceThroughOr : public OpRewritePattern<SliceWidthOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(SliceWidthOp op,
                                PatternRewriter &rewriter) const override {
    auto orOp = op.getInput().getDefiningOp<OrBitsOp>();
    if (!orOp)
      return failure();
    unsigned lo, width;
    if (!getSliceConstants(op, lo, width))
      return failure();

    for (Value operand : {orOp.getLhs(), orOp.getRhs()}) {
      auto mask = getConstantInt(operand);
      if (!mask)
        continue;
      APInt extracted = mask->lshr(lo).zextOrTrunc(width);
      if (extracted.isZero()) {
        Value other = (operand == orOp.getLhs()) ? orOp.getRhs()
                                                 : orOp.getLhs();
        rewriter.replaceOpWithNewOp<SliceWidthOp>(
            op, op.getType(), other, op.getLo(), op.getWidth());
        return success();
      }
      if (extracted.isAllOnes()) {
        rewriter.replaceOpWithNewOp<mlir::arith::ConstantOp>(
            op, op.getType(),
            IntegerAttr::get(op.getType(), APInt::getAllOnes(width)));
        return success();
      }
    }
    return failure();
  }
};

/// slice_width(xor_bits(x, const), lo, w)
///   → slice(x,lo,w)              when extracted const bits are all zero
///   → not(slice(x,lo,w))         when extracted const bits are all ones
struct SliceThroughXor : public OpRewritePattern<SliceWidthOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(SliceWidthOp op,
                                PatternRewriter &rewriter) const override {
    auto xorOp = op.getInput().getDefiningOp<XorBitsOp>();
    if (!xorOp)
      return failure();
    unsigned lo, width;
    if (!getSliceConstants(op, lo, width))
      return failure();

    for (Value operand : {xorOp.getLhs(), xorOp.getRhs()}) {
      auto mask = getConstantInt(operand);
      if (!mask)
        continue;
      APInt extracted = mask->lshr(lo).zextOrTrunc(width);
      if (extracted.isZero()) {
        Value other = (operand == xorOp.getLhs()) ? xorOp.getRhs()
                                                  : xorOp.getLhs();
        rewriter.replaceOpWithNewOp<SliceWidthOp>(
            op, op.getType(), other, op.getLo(), op.getWidth());
        return success();
      }
      if (extracted.isAllOnes()) {
        Value other = (operand == xorOp.getLhs()) ? xorOp.getRhs()
                                                  : xorOp.getLhs();
        auto inner = SliceWidthOp::create(rewriter, op.getLoc(), op.getType(),
                                          other, op.getLo(), op.getWidth());
        rewriter.replaceOpWithNewOp<NotBitsOp>(op, inner.getResult());
        return success();
      }
    }
    return failure();
  }
};

/// slice_width(not_bits(x), lo, w) → not_bits(slice_width(x, lo, w))
/// Pushes NOT inside the extract to enable further folding.
struct SliceThroughNot : public OpRewritePattern<SliceWidthOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(SliceWidthOp op,
                                PatternRewriter &rewriter) const override {
    auto notOp = op.getInput().getDefiningOp<NotBitsOp>();
    if (!notOp)
      return failure();
    auto inner = SliceWidthOp::create(rewriter, op.getLoc(), op.getType(),
                                      notOp.getInput(), op.getLo(),
                                      op.getWidth());
    rewriter.replaceOpWithNewOp<NotBitsOp>(op, inner.getResult());
    return success();
  }
};

/// slice_width(concat(hi, lo), idx, w)
///   → slice_width(lo, idx, w)      when range is entirely in lo
///   → slice_width(hi, idx-loW, w)  when range is entirely in hi
struct SliceThroughConcat : public OpRewritePattern<SliceWidthOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(SliceWidthOp op,
                                PatternRewriter &rewriter) const override {
    auto concatOp = op.getInput().getDefiningOp<ConcatOp>();
    if (!concatOp)
      return failure();
    unsigned lo, width;
    if (!getSliceConstants(op, lo, width))
      return failure();
    auto loTy = dyn_cast<IntegerType>(concatOp.getLo().getType());
    if (!loTy)
      return failure();
    unsigned loWidth = loTy.getWidth();

    // Entirely within the low operand.
    if (lo + width <= loWidth) {
      rewriter.replaceOpWithNewOp<SliceWidthOp>(
          op, op.getType(), concatOp.getLo(), op.getLo(), op.getWidth());
      return success();
    }
    // Entirely within the high operand.
    if (lo >= loWidth) {
      auto newLo = IntConstantOp::create(
          rewriter, op.getLoc(),
          getIntAttr(op.getContext(), APInt(64, lo - loWidth)));
      rewriter.replaceOpWithNewOp<SliceWidthOp>(
          op, op.getType(), concatOp.getHi(), newLo, op.getWidth());
      return success();
    }
    return failure();
  }
};

/// concat(slice_width(x, lo1, w1), slice_width(x, lo2, w2))
///   → slice_width(x, lo2, w1+w2)
/// when lo1 == lo2 + w2 (adjacent extracts from the same value, hi::lo).
struct ConcatAdjacentSlices : public OpRewritePattern<ConcatOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(ConcatOp op,
                                PatternRewriter &rewriter) const override {
    auto hiSlice = op.getHi().getDefiningOp<SliceWidthOp>();
    auto loSlice = op.getLo().getDefiningOp<SliceWidthOp>();
    if (!hiSlice || !loSlice)
      return failure();
    // Must extract from the same input.
    if (hiSlice.getInput() != loSlice.getInput())
      return failure();
    unsigned hiLo, hiW, loLo, loW;
    if (!getSliceConstants(hiSlice, hiLo, hiW) ||
        !getSliceConstants(loSlice, loLo, loW))
      return failure();
    // hi bits must be immediately above lo bits: hiLo == loLo + loW.
    if (hiLo != loLo + loW)
      return failure();
    auto newW = IntConstantOp::create(
        rewriter, op.getLoc(),
        getIntAttr(op.getContext(), APInt(64, hiW + loW)));
    rewriter.replaceOpWithNewOp<SliceWidthOp>(
        op, op.getType(), loSlice.getInput(), loSlice.getLo(), newW);
    return success();
  }
};
} // namespace

void SliceWidthOp::getCanonicalizationPatterns(RewritePatternSet &results,
                                               MLIRContext *context) {
  results.add<SliceThroughSetSlice, SliceThroughAnd, SliceThroughOr,
              SliceThroughXor, SliceThroughNot, SliceThroughConcat>(context);
}

void ConcatOp::getCanonicalizationPatterns(RewritePatternSet &results,
                                           MLIRContext *context) {
  results.add<ConcatAdjacentSlices>(context);
}

//===----------------------------------------------------------------------===//
// Concatenation fold
//===----------------------------------------------------------------------===//

OpFoldResult ConcatOp::fold(FoldAdaptor adaptor) {
  auto hi = dyn_cast_or_null<IntegerAttr>(adaptor.getHi());
  auto lo = dyn_cast_or_null<IntegerAttr>(adaptor.getLo());
  if (hi && lo) {
    auto hiTy = dyn_cast<IntegerType>(getHi().getType());
    auto loTy = dyn_cast<IntegerType>(getLo().getType());
    if (!hiTy || !loTy) return {};
    unsigned hiWidth = hiTy.getWidth();
    unsigned loWidth = loTy.getWidth();
    unsigned resultWidth = hiWidth + loWidth;
    APInt hiVal = hi.getValue().zextOrTrunc(resultWidth);
    APInt loVal = lo.getValue().zextOrTrunc(resultWidth);
    APInt result = (hiVal << loWidth) | loVal;
    return getBitsAttr(getContext(), resultWidth, result);
  }
  return {};
}

//===----------------------------------------------------------------------===//
// Conversion folds
//===----------------------------------------------------------------------===//

OpFoldResult CvtIntBitsOp::fold(FoldAdaptor adaptor) {
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  if (input) {
    auto intTy = dyn_cast<IntegerType>(getType());
    if (!intTy) return {};
    unsigned width = intTy.getWidth();
    return getBitsAttr(getContext(), width, input.getValue());
  }
  return {};
}

OpFoldResult CvtBitsUIntOp::fold(FoldAdaptor adaptor) {
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  if (input) {
    auto srcTy = dyn_cast<IntegerType>(getInput().getType());
    if (!srcTy) return {};
    unsigned srcWidth = srcTy.getWidth();
    APInt val = input.getValue().zextOrTrunc(srcWidth);
    // Zero-extend to 64 bits for the integer result.
    return getIntAttr(getContext(), val.zext(std::max(srcWidth, 64u)));
  }
  return {};
}

OpFoldResult CvtBitsSIntOp::fold(FoldAdaptor adaptor) {
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  if (input) {
    auto srcTy = dyn_cast<IntegerType>(getInput().getType());
    if (!srcTy) return {};
    unsigned srcWidth = srcTy.getWidth();
    APInt val = input.getValue().zextOrTrunc(srcWidth);
    // Sign-extend to 64 bits for the integer result.
    return getIntAttr(getContext(), val.sext(std::max(srcWidth, 64u)));
  }
  return {};
}

//===----------------------------------------------------------------------===//
// Extension folds
//===----------------------------------------------------------------------===//

OpFoldResult ZeroExtendOp::fold(FoldAdaptor adaptor) {
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  if (input) {
    auto dstTy = dyn_cast<IntegerType>(getType());
    if (!dstTy) return {};
    unsigned dstWidth = dstTy.getWidth();
    return getBitsAttr(getContext(), dstWidth,
                       input.getValue().zextOrTrunc(dstWidth));
  }
  return {};
}

OpFoldResult SignExtendOp::fold(FoldAdaptor adaptor) {
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  if (input) {
    auto srcTy = dyn_cast<IntegerType>(getInput().getType());
    auto dstTy = dyn_cast<IntegerType>(getType());
    if (!srcTy || !dstTy) return {};
    unsigned srcWidth = srcTy.getWidth();
    unsigned dstWidth = dstTy.getWidth();
    APInt val = input.getValue().zextOrTrunc(srcWidth);
    return getBitsAttr(getContext(), dstWidth, val.sext(dstWidth));
  }
  return {};
}

//===----------------------------------------------------------------------===//
// Replicate fold
//===----------------------------------------------------------------------===//

OpFoldResult ReplicateOp::fold(FoldAdaptor adaptor) {
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  auto count = dyn_cast_or_null<IntegerAttr>(adaptor.getCount());
  if (input && count) {
    auto srcTy = dyn_cast<IntegerType>(getInput().getType());
    auto dstTy = dyn_cast<IntegerType>(getType());
    if (!srcTy || !dstTy) return {};
    unsigned srcWidth = srcTy.getWidth();
    unsigned dstWidth = dstTy.getWidth();
    if (srcWidth == 0)
      return getBitsAttr(getContext(), dstWidth, APInt(dstWidth, 0));
    APInt src = input.getValue().zextOrTrunc(srcWidth);
    APInt result = APInt(dstWidth, 0);
    for (unsigned i = 0; i < dstWidth; i++)
      if (src[i % srcWidth])
        result.setBit(i);
    return getBitsAttr(getContext(), dstWidth, result);
  }
  return {};
}

//===----------------------------------------------------------------------===//
// Shift folds
//===----------------------------------------------------------------------===//

OpFoldResult LSLOp::fold(FoldAdaptor adaptor) {
  auto intTy = dyn_cast<IntegerType>(getType());
  if (!intTy) return {};
  unsigned width = intTy.getWidth();
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  auto shift = dyn_cast_or_null<IntegerAttr>(adaptor.getShift());
  if (shift && shift.getValue().isZero())
    return getInput();
  if (input && shift) {
    int64_t s = shift.getValue().getSExtValue();
    if (s <= 0)
      return getBitsAttr(getContext(), width, input.getValue());
    if (s >= (int64_t)width)
      return getBitsAttr(getContext(), width, APInt(width, 0));
    return getBitsAttr(getContext(), width, input.getValue().shl(s));
  }
  return {};
}

OpFoldResult LSROp::fold(FoldAdaptor adaptor) {
  auto intTy = dyn_cast<IntegerType>(getType());
  if (!intTy) return {};
  unsigned width = intTy.getWidth();
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  auto shift = dyn_cast_or_null<IntegerAttr>(adaptor.getShift());
  if (shift && shift.getValue().isZero())
    return getInput();
  if (input && shift) {
    int64_t s = shift.getValue().getSExtValue();
    if (s <= 0)
      return getBitsAttr(getContext(), width, input.getValue());
    if (s >= (int64_t)width)
      return getBitsAttr(getContext(), width, APInt(width, 0));
    return getBitsAttr(getContext(), width,
                       input.getValue().zextOrTrunc(width).lshr(s));
  }
  return {};
}

OpFoldResult ASROp::fold(FoldAdaptor adaptor) {
  auto intTy = dyn_cast<IntegerType>(getType());
  if (!intTy) return {};
  unsigned width = intTy.getWidth();
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  auto shift = dyn_cast_or_null<IntegerAttr>(adaptor.getShift());
  if (shift && shift.getValue().isZero())
    return getInput();
  if (input && shift) {
    int64_t s = shift.getValue().getSExtValue();
    APInt val = input.getValue().zextOrTrunc(width);
    if (s <= 0)
      return getBitsAttr(getContext(), width, val);
    return getBitsAttr(getContext(), width, val.ashr(s));
  }
  return {};
}

OpFoldResult ROROp::fold(FoldAdaptor adaptor) {
  auto intTy = dyn_cast<IntegerType>(getType());
  if (!intTy) return {};
  unsigned width = intTy.getWidth();
  auto input = dyn_cast_or_null<IntegerAttr>(adaptor.getInput());
  auto shift = dyn_cast_or_null<IntegerAttr>(adaptor.getShift());
  if (shift && shift.getValue().isZero())
    return getInput();
  if (width == 0)
    return getInput();
  if (input && shift) {
    int64_t s = shift.getValue().getSExtValue();
    unsigned r = ((s % (int64_t)width) + width) % width;
    if (r == 0)
      return getBitsAttr(getContext(), width, input.getValue());
    APInt val = input.getValue().zextOrTrunc(width);
    APInt result = val.lshr(r) | val.shl(width - r);
    return getBitsAttr(getContext(), width, result);
  }
  return {};
}

//===----------------------------------------------------------------------===//
// Real arithmetic folds
//===----------------------------------------------------------------------===//

OpFoldResult AddRealOp::fold(FoldAdaptor adaptor) {
  auto lhs = dyn_cast_or_null<RationalAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<RationalAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    // a/b + c/d = (a*d + c*b) / (b*d)
    APInt a = lhs.getNumerator(), b = lhs.getDenominator();
    APInt c = rhs.getNumerator(), d = rhs.getDenominator();
    matchWidths(a, b);
    matchWidths(c, d);
    matchWidths(a, c);
    matchWidths(b, d);
    APInt num = a * d + c * b;
    APInt den = b * d;
    return RationalAttr::getNormalized(getContext(), num, den);
  }
  return {};
}

OpFoldResult SubRealOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs()) {
    APInt zero(64, 0), one(64, 1);
    return RationalAttr::getNormalized(getContext(), zero, one);
  }
  auto lhs = dyn_cast_or_null<RationalAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<RationalAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    APInt a = lhs.getNumerator(), b = lhs.getDenominator();
    APInt c = rhs.getNumerator(), d = rhs.getDenominator();
    matchWidths(a, b);
    matchWidths(c, d);
    matchWidths(a, c);
    matchWidths(b, d);
    APInt num = a * d - c * b;
    APInt den = b * d;
    return RationalAttr::getNormalized(getContext(), num, den);
  }
  return {};
}

OpFoldResult MulRealOp::fold(FoldAdaptor adaptor) {
  auto lhs = dyn_cast_or_null<RationalAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<RationalAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    APInt a = lhs.getNumerator(), b = lhs.getDenominator();
    APInt c = rhs.getNumerator(), d = rhs.getDenominator();
    matchWidths(a, c);
    matchWidths(b, d);
    APInt num = a * c;
    APInt den = b * d;
    return RationalAttr::getNormalized(getContext(), num, den);
  }
  return {};
}

OpFoldResult DivRealOp::fold(FoldAdaptor adaptor) {
  auto lhs = dyn_cast_or_null<RationalAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<RationalAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    APInt c = rhs.getNumerator();
    if (c.isZero())
      return {};
    APInt a = lhs.getNumerator(), b = lhs.getDenominator();
    APInt d = rhs.getDenominator();
    matchWidths(a, d);
    matchWidths(b, c);
    APInt num = a * d;
    APInt den = b * c;
    return RationalAttr::getNormalized(getContext(), num, den);
  }
  return {};
}

OpFoldResult NegRealOp::fold(FoldAdaptor adaptor) {
  auto input = dyn_cast_or_null<RationalAttr>(adaptor.getInput());
  if (input)
    return RationalAttr::getNormalized(getContext(), -input.getNumerator(),
                                       input.getDenominator());
  return {};
}

OpFoldResult AbsRealOp::fold(FoldAdaptor adaptor) {
  auto input = dyn_cast_or_null<RationalAttr>(adaptor.getInput());
  if (input) {
    APInt num = input.getNumerator();
    if (num.isNegative())
      num = -num;
    return RationalAttr::getNormalized(getContext(), num,
                                       input.getDenominator());
  }
  return {};
}

//===----------------------------------------------------------------------===//
// Real comparison folds
//===----------------------------------------------------------------------===//

OpFoldResult EqRealOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), true);
  auto lhs = dyn_cast_or_null<RationalAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<RationalAttr>(adaptor.getRhs());
  if (lhs && rhs)
    return BoolAttr::get(getContext(),
                         lhs.getNumerator() == rhs.getNumerator() &&
                             lhs.getDenominator() == rhs.getDenominator());
  return {};
}

OpFoldResult NeRealOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), false);
  auto lhs = dyn_cast_or_null<RationalAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<RationalAttr>(adaptor.getRhs());
  if (lhs && rhs)
    return BoolAttr::get(getContext(),
                         lhs.getNumerator() != rhs.getNumerator() ||
                             lhs.getDenominator() != rhs.getDenominator());
  return {};
}

OpFoldResult LtRealOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), false);
  auto lhs = dyn_cast_or_null<RationalAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<RationalAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    // a/b < c/d  iff  a*d < c*b  (denominators positive after normalization)
    APInt a = lhs.getNumerator(), b = lhs.getDenominator();
    APInt c = rhs.getNumerator(), d = rhs.getDenominator();
    matchWidths(a, d);
    matchWidths(c, b);
    return BoolAttr::get(getContext(), (a * d).slt(c * b));
  }
  return {};
}

OpFoldResult LeRealOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), true);
  auto lhs = dyn_cast_or_null<RationalAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<RationalAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    APInt a = lhs.getNumerator(), b = lhs.getDenominator();
    APInt c = rhs.getNumerator(), d = rhs.getDenominator();
    matchWidths(a, d);
    matchWidths(c, b);
    return BoolAttr::get(getContext(), (a * d).sle(c * b));
  }
  return {};
}

OpFoldResult GtRealOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), false);
  auto lhs = dyn_cast_or_null<RationalAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<RationalAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    APInt a = lhs.getNumerator(), b = lhs.getDenominator();
    APInt c = rhs.getNumerator(), d = rhs.getDenominator();
    matchWidths(a, d);
    matchWidths(c, b);
    return BoolAttr::get(getContext(), (a * d).sgt(c * b));
  }
  return {};
}

OpFoldResult GeRealOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), true);
  auto lhs = dyn_cast_or_null<RationalAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<RationalAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    APInt a = lhs.getNumerator(), b = lhs.getDenominator();
    APInt c = rhs.getNumerator(), d = rhs.getDenominator();
    matchWidths(a, d);
    matchWidths(c, b);
    return BoolAttr::get(getContext(), (a * d).sge(c * b));
  }
  return {};
}

//===----------------------------------------------------------------------===//
// String comparison folds
//===----------------------------------------------------------------------===//

OpFoldResult EqStringOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), true);
  auto lhs = dyn_cast_or_null<StringAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<StringAttr>(adaptor.getRhs());
  if (lhs && rhs)
    return BoolAttr::get(getContext(), lhs.getValue() == rhs.getValue());
  return {};
}

OpFoldResult NeStringOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), false);
  auto lhs = dyn_cast_or_null<StringAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<StringAttr>(adaptor.getRhs());
  if (lhs && rhs)
    return BoolAttr::get(getContext(), lhs.getValue() != rhs.getValue());
  return {};
}

OpFoldResult ConcatStringOp::fold(FoldAdaptor adaptor) {
  auto lhs = dyn_cast_or_null<StringAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_or_null<StringAttr>(adaptor.getRhs());
  if (lhs && rhs) {
    std::string result = (lhs.getValue() + rhs.getValue()).str();
    return StringAttr::get(getContext(), result);
  }
  return {};
}

//===----------------------------------------------------------------------===//
// Enum comparison folds
//===----------------------------------------------------------------------===//

OpFoldResult EqEnumOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), true);
  return {};
}

OpFoldResult NeEnumOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), false);
  return {};
}

//===----------------------------------------------------------------------===//
// SetBitOp verifier
//===----------------------------------------------------------------------===//

LogicalResult SetBitOp::verify() {
  // TypesMatchWith handles input == result check.
  auto valType = dyn_cast<IntegerType>(getValue().getType());
  if (!valType || valType.getWidth() != 1)
    return emitOpError("value must be i1");
  return success();
}

//===----------------------------------------------------------------------===//
// Concat verifier
//===----------------------------------------------------------------------===//

LogicalResult ConcatOp::verify() {
  // Skip width check if any operand or result is dynamic-width.
  auto hiType = dyn_cast<IntegerType>(getHi().getType());
  auto loType = dyn_cast<IntegerType>(getLo().getType());
  auto resultType = dyn_cast<IntegerType>(getResult().getType());
  if (hiType && loType && resultType) {
    if (resultType.getWidth() != hiType.getWidth() + loType.getWidth())
      return emitOpError("result width must equal sum of operand widths");
  }
  return success();
}

//===----------------------------------------------------------------------===//
// Conversion verifiers
//===----------------------------------------------------------------------===//

LogicalResult ZeroExtendOp::verify() {
  auto inType = dyn_cast<IntegerType>(getInput().getType());
  auto outType = dyn_cast<IntegerType>(getResult().getType());
  if (inType && outType && outType.getWidth() < inType.getWidth())
    return emitOpError("result width must be >= input width for zero_extend");
  return success();
}

LogicalResult SignExtendOp::verify() {
  auto inType = dyn_cast<IntegerType>(getInput().getType());
  auto outType = dyn_cast<IntegerType>(getResult().getType());
  if (inType && outType && outType.getWidth() < inType.getWidth())
    return emitOpError("result width must be >= input width for sign_extend");
  return success();
}

LogicalResult TruncateOp::verify() {
  auto inType = dyn_cast<IntegerType>(getInput().getType());
  auto outType = dyn_cast<IntegerType>(getResult().getType());
  if (inType && outType && outType.getWidth() > inType.getWidth())
    return emitOpError("result width must be <= input width for truncate");
  return success();
}

//===----------------------------------------------------------------------===//
// Array verifiers
//===----------------------------------------------------------------------===//

LogicalResult ArraySetOp::verify() {
  // TypesMatchWith handles array == result check.
  auto arrayType = cast<ArrayType>(getArray().getType());
  if (getValue().getType() != arrayType.getElementType())
    return emitOpError("value type must match array element type");
  return success();
}

LogicalResult EnumArraySetOp::verify() {
  // TypesMatchWith handles array == result check.
  auto arrayType = cast<EnumArrayType>(getArray().getType());
  if (getValue().getType() != arrayType.getElementType())
    return emitOpError("value type must match array element type");
  return success();
}

//===----------------------------------------------------------------------===//
// Record op verifiers
//===----------------------------------------------------------------------===//

LogicalResult RecordCreateOp::verify() {
  auto recordType = cast<RecordType>(getResult().getType());
  if (getFields().size() != recordType.getFields().size())
    return emitOpError("field count mismatch: got ")
           << getFields().size() << " but record type has "
           << recordType.getFields().size();
  for (auto [operand, field] :
       llvm::zip(getFields(), recordType.getFields())) {
    if (operand.getType() != field.type)
      return emitOpError("field '")
             << field.name.getValue() << "' type mismatch: expected "
             << field.type << " but got " << operand.getType();
  }
  return success();
}

//===----------------------------------------------------------------------===//
// TupleCreateOp / TupleGetOp
//===----------------------------------------------------------------------===//

OpFoldResult TupleCreateOp::fold(FoldAdaptor) {
  // No constant fold; canonicalization handles tuple.get(tuple(...)).
  return {};
}

OpFoldResult TupleGetOp::fold(FoldAdaptor) {
  // tuple.get(tuple(a, b, c), i) -> elements[i]
  if (auto create = getTuple().getDefiningOp<TupleCreateOp>()) {
    auto idx = getIndex();
    if (idx < create.getElements().size())
      return create.getElements()[idx];
  }
  return {};
}

//===----------------------------------------------------------------------===//
// CaseOp
//===----------------------------------------------------------------------===//

void CaseOp::print(OpAsmPrinter &p) {
  p << " " << getScrutinee() << " : " << getScrutinee().getType();
  if (!getResults().empty())
    p << " -> (" << getResultTypes() << ")";
  p << " ";
  p.printRegion(getBody(), /*printEntryBlockArgs=*/false);
  p.printOptionalAttrDict((*this)->getAttrs());
}

ParseResult CaseOp::parse(OpAsmParser &parser, OperationState &result) {
  OpAsmParser::UnresolvedOperand scrutinee;
  Type scrutineeType;
  if (parser.parseOperand(scrutinee) || parser.parseColonType(scrutineeType) ||
      parser.resolveOperand(scrutinee, scrutineeType, result.operands))
    return failure();

  if (succeeded(parser.parseOptionalArrow())) {
    SmallVector<Type> resultTypes;
    if (parser.parseLParen() || parser.parseTypeList(resultTypes) ||
        parser.parseRParen())
      return failure();
    result.addTypes(resultTypes);
  }

  Region *body = result.addRegion();
  if (parser.parseRegion(*body, /*arguments=*/{}))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

LogicalResult CaseOp::verify() {
  // Basic validation: body should not be empty.
  if (getBody().empty())
    return emitOpError("case body must not be empty");
  return success();
}

//===----------------------------------------------------------------------===//
// WhenOp
//===----------------------------------------------------------------------===//

void WhenOp::print(OpAsmPrinter &p) {
  p << " " << getPatterns() << " ";
  p.printRegion(getBody(), /*printEntryBlockArgs=*/false);
  p.printOptionalAttrDict((*this)->getAttrs(), {"patterns"});
}

ParseResult WhenOp::parse(OpAsmParser &parser, OperationState &result) {
  ArrayAttr patterns;
  if (parser.parseAttribute(patterns))
    return failure();
  result.addAttribute("patterns", patterns);

  Region *body = result.addRegion();
  if (parser.parseRegion(*body, /*arguments=*/{}))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

//===----------------------------------------------------------------------===//
// WriteRegOp
//===----------------------------------------------------------------------===//

void WriteRegOp::print(OpAsmPrinter &p) {
  p << " " << getRegName() << "(";
  llvm::interleaveComma(getIndices(), p);
  p << "), " << getValue();
  p.printOptionalAttrDict((*this)->getAttrs(), {"reg_name"});
  p << " : (";
  llvm::interleaveComma(getIndices().getTypes(), p);
  p << "), " << getValue().getType();
}

ParseResult WriteRegOp::parse(OpAsmParser &parser, OperationState &result) {
  StringAttr regName;
  if (parser.parseAttribute(regName))
    return failure();
  result.addAttribute("reg_name", regName);

  SmallVector<OpAsmParser::UnresolvedOperand> indices;
  if (parser.parseLParen() ||
      parser.parseOperandList(indices) ||
      parser.parseRParen() || parser.parseComma())
    return failure();

  OpAsmParser::UnresolvedOperand value;
  if (parser.parseOperand(value))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  // Parse types: (index_types), value_type
  SmallVector<Type> indexTypes;
  Type valueType;
  if (parser.parseColon() || parser.parseLParen() ||
      parser.parseTypeList(indexTypes) || parser.parseRParen() ||
      parser.parseComma() || parser.parseType(valueType))
    return failure();

  if (parser.resolveOperands(indices, indexTypes, parser.getCurrentLocation(),
                             result.operands) ||
      parser.resolveOperand(value, valueType, result.operands))
    return failure();

  return success();
}

//===----------------------------------------------------------------------===//
// Shared helpers for record-like ops (RecordCreateOp, ExceptionOp)
//===----------------------------------------------------------------------===//

/// Print a record-like construct: `<name> {f1 = %v1, f2 = %v2} : <type>`.
template <typename ConcreteOp, typename FieldedType>
static void printFieldedOp(ConcreteOp op, OpAsmPrinter &p,
                           StringRef nameAttr) {
  p << " " << op->getAttr(nameAttr) << " {";
  auto type = cast<FieldedType>(op.getResult().getType());
  llvm::interleaveComma(
      llvm::zip(type.getFields(), op.getFields()), p,
      [&](auto pair) {
        p << std::get<0>(pair).name.getValue() << " = " << std::get<1>(pair);
      });
  p << "}";
  p.printOptionalAttrDict(op->getAttrs(), {nameAttr});
  p << " : " << op.getResult().getType();
}

/// Parse a record-like construct: `<name> {f1 = %v1, f2 = %v2} : <type>`.
template <typename FieldedType>
static ParseResult parseFieldedOp(OpAsmParser &parser, OperationState &result,
                                  StringRef nameAttr, StringRef typeDesc) {
  StringAttr name;
  if (parser.parseAttribute(name))
    return failure();
  result.addAttribute(nameAttr, name);

  SmallVector<OpAsmParser::UnresolvedOperand> fieldOperands;
  if (parser.parseCommaSeparatedList(AsmParser::Delimiter::Braces,
                                     [&]() -> ParseResult {
    std::string fieldName;
    OpAsmParser::UnresolvedOperand operand;
    if (parser.parseKeywordOrString(&fieldName) || parser.parseEqual() ||
        parser.parseOperand(operand))
      return failure();
    fieldOperands.push_back(operand);
    return success();
  }))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  Type resultType;
  if (parser.parseColonType(resultType))
    return failure();
  result.addTypes(resultType);

  auto fieldedType = dyn_cast<FieldedType>(resultType);
  if (!fieldedType)
    return parser.emitError(parser.getCurrentLocation(),
                            "expected " + typeDesc + " type");

  for (size_t i = 0; i < fieldOperands.size(); ++i) {
    Type fieldType = i < fieldedType.getFields().size()
                         ? fieldedType.getFields()[i].type
                         : Type();
    if (!fieldType)
      return parser.emitError(parser.getCurrentLocation(),
                              "too many field operands");
    if (parser.resolveOperand(fieldOperands[i], fieldType, result.operands))
      return failure();
  }

  return success();
}

//===----------------------------------------------------------------------===//
// RecordCreateOp
//===----------------------------------------------------------------------===//

void RecordCreateOp::print(OpAsmPrinter &p) {
  printFieldedOp<RecordCreateOp, RecordType>(*this, p, "record_name");
}

ParseResult RecordCreateOp::parse(OpAsmParser &parser,
                                  OperationState &result) {
  return parseFieldedOp<RecordType>(parser, result, "record_name", "record");
}

//===----------------------------------------------------------------------===//
// ExceptionOp
//===----------------------------------------------------------------------===//

void ExceptionOp::print(OpAsmPrinter &p) {
  printFieldedOp<ExceptionOp, ExceptionType>(*this, p, "exception_name");
}

ParseResult ExceptionOp::parse(OpAsmParser &parser, OperationState &result) {
  return parseFieldedOp<ExceptionType>(parser, result, "exception_name",
                                       "exception");
}

//===----------------------------------------------------------------------===//
// TryOp
//===----------------------------------------------------------------------===//

void TryOp::print(OpAsmPrinter &p) {
  if (!getResults().empty())
    p << " -> (" << getResultTypes() << ")";
  p << " ";
  p.printRegion(getTryBody(), /*printEntryBlockArgs=*/false);
  for (auto &catchRegion : getCatchRegions()) {
    p << " catch ";
    p.printRegion(catchRegion, /*printEntryBlockArgs=*/true);
  }
  p.printOptionalAttrDict((*this)->getAttrs());
}

ParseResult TryOp::parse(OpAsmParser &parser, OperationState &result) {
  if (succeeded(parser.parseOptionalArrow())) {
    SmallVector<Type> resultTypes;
    if (parser.parseLParen() || parser.parseTypeList(resultTypes) ||
        parser.parseRParen())
      return failure();
    result.addTypes(resultTypes);
  }

  // Parse try body.
  Region *tryBody = result.addRegion();
  if (parser.parseRegion(*tryBody, /*arguments=*/{}))
    return failure();

  // Parse catch regions.
  while (succeeded(parser.parseOptionalKeyword("catch"))) {
    Region *catchRegion = result.addRegion();
    if (parser.parseRegion(*catchRegion))
      return failure();
  }

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

LogicalResult TryOp::verify() {
  if (getTryBody().empty())
    return emitOpError("try body must not be empty");
  return success();
}

//===----------------------------------------------------------------------===//
// AllocLocalOp (PromotableAllocationOpInterface)
//===----------------------------------------------------------------------===//

SmallVector<MemorySlot> AllocLocalOp::getPromotableSlots() {
  auto refTy = mlir::cast<RefType>(getResult().getType());
  return {MemorySlot{getResult(), refTy.getElementType()}};
}

Value AllocLocalOp::getDefaultValue(const MemorySlot &slot,
                                    OpBuilder &builder) {
  return ArbitraryOp::create(builder, getLoc(), slot.elemType);
}

void AllocLocalOp::handleBlockArgument(const MemorySlot &slot,
                                       BlockArgument argument,
                                       OpBuilder &builder) {}

std::optional<PromotableAllocationOpInterface>
AllocLocalOp::handlePromotionComplete(const MemorySlot &slot,
                                      Value defaultValue,
                                      OpBuilder &builder) {
  if (defaultValue && defaultValue.use_empty())
    defaultValue.getDefiningOp()->erase();
  erase();
  return std::nullopt;
}

//===----------------------------------------------------------------------===//
// ReadLocalOp (PromotableMemOpInterface)
//===----------------------------------------------------------------------===//

bool ReadLocalOp::loadsFrom(const MemorySlot &slot) {
  return getRef() == slot.ptr;
}

bool ReadLocalOp::storesTo(const MemorySlot &slot) { return false; }

Value ReadLocalOp::getStored(const MemorySlot &slot, OpBuilder &builder,
                             Value reachingDef,
                             const DataLayout &dataLayout) {
  llvm_unreachable("getStored should not be called on ReadLocalOp");
}

bool ReadLocalOp::canUsesBeRemoved(
    const MemorySlot &slot,
    const SmallPtrSetImpl<OpOperand *> &blockingUses,
    SmallVectorImpl<OpOperand *> &newBlockingUses,
    const DataLayout &dataLayout) {
  if (blockingUses.size() != 1)
    return false;
  Value blockingUse = (*blockingUses.begin())->get();
  return blockingUse == slot.ptr && getRef() == slot.ptr;
}

DeletionKind ReadLocalOp::removeBlockingUses(
    const MemorySlot &slot,
    const SmallPtrSetImpl<OpOperand *> &blockingUses, OpBuilder &builder,
    Value reachingDefinition, const DataLayout &dataLayout) {
  getResult().replaceAllUsesWith(reachingDefinition);
  return DeletionKind::Delete;
}

//===----------------------------------------------------------------------===//
// WriteLocalOp (PromotableMemOpInterface)
//===----------------------------------------------------------------------===//

bool WriteLocalOp::loadsFrom(const MemorySlot &slot) { return false; }

bool WriteLocalOp::storesTo(const MemorySlot &slot) {
  return getRef() == slot.ptr;
}

Value WriteLocalOp::getStored(const MemorySlot &slot, OpBuilder &builder,
                              Value reachingDef,
                              const DataLayout &dataLayout) {
  return getValue();
}

bool WriteLocalOp::canUsesBeRemoved(
    const MemorySlot &slot,
    const SmallPtrSetImpl<OpOperand *> &blockingUses,
    SmallVectorImpl<OpOperand *> &newBlockingUses,
    const DataLayout &dataLayout) {
  if (blockingUses.size() != 1)
    return false;
  Value blockingUse = (*blockingUses.begin())->get();
  return blockingUse == slot.ptr && getRef() == slot.ptr &&
         getValue() != slot.ptr;
}

DeletionKind WriteLocalOp::removeBlockingUses(
    const MemorySlot &slot,
    const SmallPtrSetImpl<OpOperand *> &blockingUses, OpBuilder &builder,
    Value reachingDefinition, const DataLayout &dataLayout) {
  return DeletionKind::Delete;
}

//===----------------------------------------------------------------------===//
// GlobalOp
//===----------------------------------------------------------------------===//

// asl.global "name" : type { ... }
// asl.global "name" : type
void GlobalOp::print(OpAsmPrinter &p) {
  p << " ";
  p.printSymbolName(getSymName());
  p.printOptionalAttrDict((*this)->getAttrs(), {"sym_name", "type"});
  p << " : " << getType();
  if (!getInitializer().empty()) {
    p << " ";
    p.printRegion(getInitializer(), /*printEntryBlockArgs=*/false);
  }
}

ParseResult GlobalOp::parse(OpAsmParser &parser, OperationState &result) {
  StringAttr nameAttr;
  if (parser.parseSymbolName(nameAttr, "sym_name", result.attributes) ||
      parser.parseOptionalAttrDict(result.attributes))
    return failure();

  Type type;
  if (parser.parseColonType(type))
    return failure();
  result.addAttribute("type", TypeAttr::get(type));

  // Optional initializer region.
  Region *region = result.addRegion();
  parser.parseOptionalRegion(*region);
  return success();
}

