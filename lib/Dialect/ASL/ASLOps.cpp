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
// BitsConstantOp
//===----------------------------------------------------------------------===//

void BitsConstantOp::print(OpAsmPrinter &p) {
  SmallString<64> str;
  getValue().toStringUnsigned(str);
  p << " " << str;
  p << " : " << getResult().getType();
}

ParseResult BitsConstantOp::parse(OpAsmParser &parser,
                                  OperationState &result) {
  BitsType type;
  // Parse: <integer> `:` <bits-type>
  auto loc = parser.getCurrentLocation();
  APInt intValue;
  auto intResult = parser.parseOptionalInteger(intValue);
  if (!intResult.has_value() || failed(*intResult))
    return parser.emitError(loc, "expected integer value");
  if (parser.parseColon() || parser.parseCustomTypeWithFallback(type))
    return failure();
  result.addTypes(type);

  unsigned width = type.getWidth();
  if (width == 0) {
    intValue = APInt::getZero(0);
  } else if (width > intValue.getBitWidth()) {
    intValue = intValue.sext(width);
  } else if (width < intValue.getBitWidth()) {
    unsigned neededBits = intValue.isNegative() ? intValue.getSignificantBits()
                                                : intValue.getActiveBits();
    if (width < neededBits)
      return parser.emitError(loc, "constant out of range for result type");
    intValue = intValue.trunc(width);
  }

  auto builtinType = parser.getBuilder().getIntegerType(width);
  result.addAttribute("value",
                      parser.getBuilder().getIntegerAttr(builtinType, intValue));
  return success();
}

OpFoldResult BitsConstantOp::fold(FoldAdaptor adaptor) {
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

/// Helper: create an IntegerAttr suitable for BitsType results.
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
  unsigned width = cast<BitsType>(getType()).getWidth();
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
  unsigned width = cast<BitsType>(getType()).getWidth();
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
  unsigned width = cast<BitsType>(getType()).getWidth();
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
  unsigned width = cast<BitsType>(getType()).getWidth();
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
  unsigned width = cast<BitsType>(getType()).getWidth();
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
    unsigned width = cast<BitsType>(getType()).getWidth();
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
  auto valType = dyn_cast<BitsType>(getValue().getType());
  if (!valType || valType.getWidth() != 1)
    return emitOpError("value must be !asl.bits<1>");
  return success();
}

//===----------------------------------------------------------------------===//
// Concat verifier
//===----------------------------------------------------------------------===//

LogicalResult ConcatOp::verify() {
  auto hiType = cast<BitsType>(getHi().getType());
  auto loType = cast<BitsType>(getLo().getType());
  auto resultType = cast<BitsType>(getResult().getType());
  if (resultType.getWidth() != hiType.getWidth() + loType.getWidth())
    return emitOpError("result width must equal sum of operand widths");
  return success();
}

//===----------------------------------------------------------------------===//
// Conversion verifiers
//===----------------------------------------------------------------------===//

LogicalResult ZeroExtendOp::verify() {
  auto inType = cast<BitsType>(getInput().getType());
  auto outType = cast<BitsType>(getResult().getType());
  if (outType.getWidth() < inType.getWidth())
    return emitOpError("result width must be >= input width for zero_extend");
  return success();
}

LogicalResult SignExtendOp::verify() {
  auto inType = cast<BitsType>(getInput().getType());
  auto outType = cast<BitsType>(getResult().getType());
  if (outType.getWidth() < inType.getWidth())
    return emitOpError("result width must be >= input width for sign_extend");
  return success();
}

LogicalResult TruncateOp::verify() {
  auto inType = cast<BitsType>(getInput().getType());
  auto outType = cast<BitsType>(getResult().getType());
  if (outType.getWidth() > inType.getWidth())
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
// IfOp
//===----------------------------------------------------------------------===//

void IfOp::build(OpBuilder &builder, OperationState &result, Value cond,
                 bool withElseRegion) {
  result.addOperands(cond);
  Region *thenRegion = result.addRegion();
  thenRegion->emplaceBlock();
  Region *elseRegion = result.addRegion();
  if (withElseRegion)
    elseRegion->emplaceBlock();
}

void IfOp::print(OpAsmPrinter &p) {
  p << " " << getCondition();
  if (!getResults().empty()) {
    p << " -> (" << getResultTypes() << ")";
  }
  p << " ";
  p.printRegion(getThenRegion(), /*printEntryBlockArgs=*/false);
  if (hasElse()) {
    p << " else ";
    p.printRegion(getElseRegion(), /*printEntryBlockArgs=*/false);
  }
  p.printOptionalAttrDict((*this)->getAttrs());
}

ParseResult IfOp::parse(OpAsmParser &parser, OperationState &result) {
  OpAsmParser::UnresolvedOperand cond;
  Type condType = parser.getBuilder().getI1Type();
  if (parser.parseOperand(cond) ||
      parser.resolveOperand(cond, condType, result.operands))
    return failure();

  // Parse optional result types.
  if (succeeded(parser.parseOptionalArrow())) {
    SmallVector<Type> resultTypes;
    if (parser.parseLParen() || parser.parseTypeList(resultTypes) ||
        parser.parseRParen())
      return failure();
    result.addTypes(resultTypes);
  }

  // Parse 'then' region.
  Region *thenRegion = result.addRegion();
  if (parser.parseRegion(*thenRegion, /*arguments=*/{}))
    return failure();

  // Parse optional 'else' region.
  Region *elseRegion = result.addRegion();
  if (succeeded(parser.parseOptionalKeyword("else"))) {
    if (parser.parseRegion(*elseRegion, /*arguments=*/{}))
      return failure();
  }

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

LogicalResult IfOp::verify() {
  if (!getResults().empty() && !hasElse())
    return emitOpError("must have an else region when yielding values");
  return success();
}

void IfOp::getSuccessorRegions(RegionBranchPoint point,
                               SmallVectorImpl<RegionSuccessor> &regions) {
  // From then/else regions, branch back to parent.
  if (!point.isParent()) {
    regions.push_back(RegionSuccessor::parent());
    return;
  }
  // From parent, branch to then and else (or parent if no else).
  regions.push_back(RegionSuccessor(&getThenRegion()));
  if (hasElse())
    regions.push_back(RegionSuccessor(&getElseRegion()));
  else
    regions.push_back(RegionSuccessor::parent());
}

ValueRange IfOp::getSuccessorInputs(RegionSuccessor successor) {
  return successor.isParent() ? ValueRange(getResults()) : ValueRange();
}

void IfOp::getEntrySuccessorRegions(
    ArrayRef<Attribute> operands,
    SmallVectorImpl<RegionSuccessor> &regions) {
  FoldAdaptor adaptor(operands, *this);
  auto boolAttr = mlir::dyn_cast_or_null<BoolAttr>(adaptor.getCondition());
  // If condition is unknown or true, then region is reachable.
  if (!boolAttr || boolAttr.getValue())
    regions.emplace_back(&getThenRegion());
  // If condition is unknown or false, else region (or parent) is reachable.
  if (!boolAttr || !boolAttr.getValue()) {
    if (hasElse())
      regions.emplace_back(&getElseRegion());
    else
      regions.emplace_back(RegionSuccessor::parent());
  }
}

void IfOp::getRegionInvocationBounds(
    ArrayRef<Attribute> operands,
    SmallVectorImpl<InvocationBounds> &invocationBounds) {
  auto cond = mlir::dyn_cast_or_null<BoolAttr>(operands[0]);
  if (cond) {
    // Known condition: one region runs once, the other zero times.
    invocationBounds.emplace_back(0, cond.getValue() ? 1 : 0);
    invocationBounds.emplace_back(0, cond.getValue() ? 0 : 1);
  } else {
    invocationBounds.assign(2, {0, 1});
  }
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
// ForOp
//===----------------------------------------------------------------------===//

void ForOp::print(OpAsmPrinter &p) {
  p << " " << getInductionVar() << " = " << getLowerBound();
  if (getDownward())
    p << " downto ";
  else
    p << " to ";
  p << getUpperBound();

  if (!getIterArgs().empty()) {
    p << " iter_args(";
    llvm::interleaveComma(
        llvm::zip(getRegionIterArgs(), getIterArgs()), p,
        [&](auto pair) {
          p << std::get<0>(pair) << " = " << std::get<1>(pair);
        });
    p << ")";
  }

  if (!getResults().empty())
    p << " -> (" << getResultTypes() << ")";

  if (auto limit = getLooplimit())
    p << " looplimit " << *limit;

  p << " ";
  p.printRegion(getBody(), /*printEntryBlockArgs=*/false);
  p.printOptionalAttrDict((*this)->getAttrs(),
                          {"downward", "looplimit"});
}

ParseResult ForOp::parse(OpAsmParser &parser, OperationState &result) {
  auto &builder = parser.getBuilder();
  Type intType = IntType::get(builder.getContext());

  // Parse induction variable.
  OpAsmParser::Argument inductionVar;
  inductionVar.type = intType;

  OpAsmParser::UnresolvedOperand lowerBound, upperBound;
  if (parser.parseArgument(inductionVar) || parser.parseEqual() ||
      parser.parseOperand(lowerBound))
    return failure();

  // Parse direction.
  bool downward = false;
  if (succeeded(parser.parseOptionalKeyword("downto")))
    downward = true;
  else if (parser.parseKeyword("to"))
    return failure();

  if (downward)
    result.addAttribute("downward", builder.getUnitAttr());

  if (parser.parseOperand(upperBound) ||
      parser.resolveOperand(lowerBound, intType, result.operands) ||
      parser.resolveOperand(upperBound, intType, result.operands))
    return failure();

  // Parse optional iter_args.
  SmallVector<OpAsmParser::Argument> regionArgs;
  SmallVector<OpAsmParser::UnresolvedOperand> iterOperands;
  regionArgs.push_back(inductionVar);

  if (succeeded(parser.parseOptionalKeyword("iter_args"))) {
    if (parser.parseLParen())
      return failure();
    do {
      OpAsmParser::Argument arg;
      OpAsmParser::UnresolvedOperand operand;
      if (parser.parseArgument(arg) || parser.parseEqual() ||
          parser.parseOperand(operand))
        return failure();
      regionArgs.push_back(arg);
      iterOperands.push_back(operand);
    } while (succeeded(parser.parseOptionalComma()));
    if (parser.parseRParen())
      return failure();
  }

  // Parse optional result types.
  SmallVector<Type> resultTypes;
  if (succeeded(parser.parseOptionalArrow())) {
    if (parser.parseLParen() || parser.parseTypeList(resultTypes) ||
        parser.parseRParen())
      return failure();
    result.addTypes(resultTypes);
  }

  // Resolve iter_args operand types from result types.
  for (size_t i = 0; i < iterOperands.size(); ++i) {
    Type type = i < resultTypes.size() ? resultTypes[i] : intType;
    regionArgs[i + 1].type = type;
    if (parser.resolveOperand(iterOperands[i], type, result.operands))
      return failure();
  }

  // Parse optional looplimit.
  if (succeeded(parser.parseOptionalKeyword("looplimit"))) {
    int64_t limit;
    if (parser.parseInteger(limit))
      return failure();
    result.addAttribute("looplimit", builder.getI64IntegerAttr(limit));
  }

  // Parse body region.
  Region *body = result.addRegion();
  if (parser.parseRegion(*body, regionArgs))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

LogicalResult ForOp::verify() {
  if (getBody().getNumArguments() !=
      static_cast<unsigned>(1 + getIterArgs().size()))
    return emitOpError("body block argument count mismatch");
  return success();
}

//===----------------------------------------------------------------------===//
// WhileOp
//===----------------------------------------------------------------------===//

void WhileOp::print(OpAsmPrinter &p) {
  if (!getIterArgs().empty()) {
    p << " iter_args(";
    llvm::interleaveComma(getIterArgs(), p,
                          [&](Value v) { p << v << " : " << v.getType(); });
    p << ")";
  }

  if (!getResults().empty())
    p << " -> (" << getResultTypes() << ")";

  if (auto limit = getLooplimit())
    p << " looplimit " << *limit;

  p << " ";
  p.printRegion(getCondRegion(), /*printEntryBlockArgs=*/true);
  p << " do ";
  p.printRegion(getBodyRegion(), /*printEntryBlockArgs=*/true);
  p.printOptionalAttrDict((*this)->getAttrs(), {"looplimit"});
}

ParseResult WhileOp::parse(OpAsmParser &parser, OperationState &result) {
  auto &builder = parser.getBuilder();

  SmallVector<OpAsmParser::UnresolvedOperand> iterOperands;
  SmallVector<Type> iterTypes;

  if (succeeded(parser.parseOptionalKeyword("iter_args"))) {
    if (parser.parseLParen())
      return failure();
    do {
      OpAsmParser::UnresolvedOperand operand;
      Type type;
      if (parser.parseOperand(operand) || parser.parseColonType(type))
        return failure();
      iterOperands.push_back(operand);
      iterTypes.push_back(type);
    } while (succeeded(parser.parseOptionalComma()));
    if (parser.parseRParen())
      return failure();
  }

  for (size_t i = 0; i < iterOperands.size(); ++i) {
    if (parser.resolveOperand(iterOperands[i], iterTypes[i], result.operands))
      return failure();
  }

  if (succeeded(parser.parseOptionalArrow())) {
    SmallVector<Type> resultTypes;
    if (parser.parseLParen() || parser.parseTypeList(resultTypes) ||
        parser.parseRParen())
      return failure();
    result.addTypes(resultTypes);
  }

  if (succeeded(parser.parseOptionalKeyword("looplimit"))) {
    int64_t limit;
    if (parser.parseInteger(limit))
      return failure();
    result.addAttribute("looplimit", builder.getI64IntegerAttr(limit));
  }

  Region *condRegion = result.addRegion();
  if (parser.parseRegion(*condRegion))
    return failure();

  if (parser.parseKeyword("do"))
    return failure();

  Region *bodyRegion = result.addRegion();
  if (parser.parseRegion(*bodyRegion))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

LogicalResult WhileOp::verify() { return success(); }

//===----------------------------------------------------------------------===//
// RepeatOp
//===----------------------------------------------------------------------===//

void RepeatOp::print(OpAsmPrinter &p) {
  if (auto limit = getLooplimit())
    p << " looplimit " << *limit;
  p << " ";
  p.printRegion(getBody(), /*printEntryBlockArgs=*/false);
  p.printOptionalAttrDict((*this)->getAttrs(), {"looplimit"});
}

ParseResult RepeatOp::parse(OpAsmParser &parser, OperationState &result) {
  auto &builder = parser.getBuilder();

  if (succeeded(parser.parseOptionalKeyword("looplimit"))) {
    int64_t limit;
    if (parser.parseInteger(limit))
      return failure();
    result.addAttribute("looplimit", builder.getI64IntegerAttr(limit));
  }

  Region *body = result.addRegion();
  if (parser.parseRegion(*body, /*arguments=*/{}))
    return failure();

  if (parser.parseOptionalAttrDict(result.attributes))
    return failure();

  return success();
}

LogicalResult RepeatOp::verify() { return success(); }

//===----------------------------------------------------------------------===//
// FuncOp
//===----------------------------------------------------------------------===//

void FuncOp::build(OpBuilder &builder, OperationState &result, StringRef name,
                   FunctionType type, ArrayRef<NamedAttribute> attrs,
                   ArrayRef<DictionaryAttr> argAttrs) {
  result.addAttribute(SymbolTable::getSymbolAttrName(),
                      builder.getStringAttr(name));
  result.addAttribute(getFunctionTypeAttrName(result.name),
                      TypeAttr::get(type));
  result.attributes.append(attrs.begin(), attrs.end());
  result.addRegion();

  if (argAttrs.empty())
    return;
  assert(type.getNumInputs() == argAttrs.size());
  call_interface_impl::addArgAndResultAttrs(
      builder, result, argAttrs, /*resultAttrs=*/{},
      getArgAttrsAttrName(result.name), getResAttrsAttrName(result.name));
}

void FuncOp::print(OpAsmPrinter &p) {
  function_interface_impl::printFunctionOp(
      p, *this, /*isVariadic=*/false,
      getFunctionTypeAttrName(), getArgAttrsAttrName(), getResAttrsAttrName());
  // Print extra attributes.
  SmallVector<StringRef> elided = {
      SymbolTable::getSymbolAttrName(), getFunctionTypeAttrName(),
      getArgAttrsAttrName(), getResAttrsAttrName()};
  SmallVector<NamedAttribute> extraAttrs;
  for (auto &attr : (*this)->getAttrs()) {
    if (llvm::is_contained(elided, attr.getName()))
      continue;
    extraAttrs.push_back(attr);
  }
  if (!extraAttrs.empty()) {
    p << " attributes ";
    p.printOptionalAttrDict(extraAttrs);
  }
}

ParseResult FuncOp::parse(OpAsmParser &parser, OperationState &result) {
  auto buildFuncType =
      [](Builder &builder, ArrayRef<Type> argTypes, ArrayRef<Type> results,
         function_interface_impl::VariadicFlag,
         std::string &) { return builder.getFunctionType(argTypes, results); };

  return function_interface_impl::parseFunctionOp(
      parser, result, /*allowVariadic=*/false,
      getFunctionTypeAttrName(result.name), buildFuncType,
      getArgAttrsAttrName(result.name), getResAttrsAttrName(result.name));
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
// CallOp
//===----------------------------------------------------------------------===//

LogicalResult
CallOp::verifySymbolUses(SymbolTableCollection &symbolTable) {
  // Verify that the callee attribute refers to a valid ASL function.
  auto fnAttr = (*this)->getAttrOfType<FlatSymbolRefAttr>("callee");
  if (!fnAttr)
    return emitOpError("requires a 'callee' symbol reference attribute");

  auto fn =
      symbolTable.lookupNearestSymbolFrom<FuncOp>(*this, fnAttr.getAttr());
  if (!fn)
    return emitOpError() << "'" << fnAttr.getValue()
                         << "' does not reference a valid function";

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

