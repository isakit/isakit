#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/OpImplementation.h"
#include "llvm/ADT/SmallString.h"

using namespace slkit;
using namespace slkit::ap;
using namespace mlir;

// ap.constant <integer> : <type>

ParseResult ConstantOp::parse(OpAsmParser &parser, OperationState &result) {
  // Parse optional minus sign and integer value.
  bool negative = succeeded(parser.parseOptionalMinus());
  APInt rawValue;
  auto valueLoc = parser.getCurrentLocation();
  OptionalParseResult intResult = parser.parseOptionalInteger(rawValue);
  if (!intResult.has_value())
    return parser.emitError(valueLoc, "expected integer literal");
  if (failed(*intResult))
    return failure();

  if (negative) {
    // Extend by one bit for the sign, then negate.
    rawValue = rawValue.zext(rawValue.getBitWidth() + 1);
    rawValue.negate();
    rawValue = rawValue.trunc(rawValue.getSignificantBits());
  }

  Type resultType;
  if (parser.parseColon() || parser.parseType(resultType))
    return failure();

  unsigned width = std::max(rawValue.getBitWidth(), (unsigned)1);
  auto intType = IntegerType::get(parser.getContext(), width);
  result.addAttribute("value", IntegerAttr::get(intType, rawValue));
  result.addTypes(resultType);
  return success();
}

void ConstantOp::print(OpAsmPrinter &printer) {
  printer << ' ';
  getValue().print(printer.getStream(), /*isSigned=*/true);
  printer << " : " << getType();
}

// ap.rconstant <numerator> / <denominator> : <type>

static ParseResult parseSignedAPInt(AsmParser &parser, APInt &result) {
  bool negative = succeeded(parser.parseOptionalMinus());
  auto loc = parser.getCurrentLocation();
  OptionalParseResult intResult = parser.parseOptionalInteger(result);
  if (!intResult.has_value())
    return parser.emitError(loc, "expected integer literal");
  if (failed(*intResult))
    return failure();
  if (negative) {
    result = result.zext(result.getBitWidth() + 1);
    result.negate();
    result = result.trunc(result.getSignificantBits());
  }
  return success();
}

ParseResult RConstantOp::parse(OpAsmParser &parser, OperationState &result) {
  APInt num, den;
  if (parseSignedAPInt(parser, num) || parser.parseSlash() ||
      parseSignedAPInt(parser, den))
    return failure();

  Type resultType;
  if (parser.parseColon() || parser.parseType(resultType))
    return failure();

  result.addAttribute("value",
                       makeRationalAttr(parser.getContext(), num, den));
  result.addTypes(resultType);
  return success();
}

void RConstantOp::print(OpAsmPrinter &printer) {
  printer << ' ';
  getValue().getNumerator().print(printer.getStream(), /*isSigned=*/true);
  printer << " / ";
  getValue().getDenominator().print(printer.getStream(), /*isSigned=*/true);
  printer << " : " << getType();
}

// Fold helpers

// Create an IntegerAttr with the minimum bitwidth needed for the value.
static IntegerAttr makeAttr(MLIRContext *ctx, APInt val) {
  unsigned bits = val.getSignificantBits();
  val = val.trunc(bits);
  auto ty = IntegerType::get(ctx, bits);
  return IntegerAttr::get(ty, val);
}

// Extract APInt from an Attribute, or return std::nullopt.
static std::optional<APInt> getInt(Attribute attr) {
  if (auto intAttr = dyn_cast_or_null<IntegerAttr>(attr))
    return intAttr.getValue();
  return std::nullopt;
}

// Sign-extend two APInts to a common width.
static void matchWidth(APInt &a, APInt &b) {
  unsigned w = std::max(a.getBitWidth(), b.getBitWidth());
  a = a.sext(w);
  b = b.sext(w);
}

// Constant fold

OpFoldResult ConstantOp::fold(FoldAdaptor adaptor) {
  return getValueAttr();
}

OpFoldResult RConstantOp::fold(FoldAdaptor adaptor) {
  return getValueAttr();
}

// Integer binary folds

OpFoldResult AddIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r)
    return {};
  APInt lv = *l, rv = *r;
  unsigned w = std::max(lv.getBitWidth(), rv.getBitWidth()) + 1;
  lv = lv.sext(w);
  rv = rv.sext(w);
  return makeAttr(getContext(), lv + rv);
}

OpFoldResult SubIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r)
    return {};
  APInt lv = *l, rv = *r;
  unsigned w = std::max(lv.getBitWidth(), rv.getBitWidth()) + 1;
  lv = lv.sext(w);
  rv = rv.sext(w);
  return makeAttr(getContext(), lv - rv);
}

OpFoldResult MulIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r)
    return {};
  APInt lv = *l, rv = *r;
  unsigned w = lv.getBitWidth() + rv.getBitWidth();
  lv = lv.sext(w);
  rv = rv.sext(w);
  return makeAttr(getContext(), lv * rv);
}

OpFoldResult DivIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r || r->isZero())
    return {};
  APInt lv = *l, rv = *r;
  matchWidth(lv, rv);
  // sdiv truncates toward zero.
  return makeAttr(getContext(), lv.sdiv(rv));
}

OpFoldResult FloorDivIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r || r->isZero())
    return {};
  APInt lv = *l, rv = *r;
  matchWidth(lv, rv);
  APInt q = lv.sdiv(rv);
  APInt rem = lv.srem(rv);
  // Adjust toward -inf: if remainder is non-zero and signs differ, subtract 1.
  if (!rem.isZero() && (lv.isNegative() != rv.isNegative()))
    q -= 1;
  return makeAttr(getContext(), q);
}

OpFoldResult CeilDivIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r || r->isZero())
    return {};
  APInt lv = *l, rv = *r;
  matchWidth(lv, rv);
  APInt q = lv.sdiv(rv);
  APInt rem = lv.srem(rv);
  // Adjust toward +inf: if remainder is non-zero and signs agree, add 1.
  if (!rem.isZero() && (lv.isNegative() == rv.isNegative()))
    q += 1;
  return makeAttr(getContext(), q);
}

OpFoldResult RemIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r || r->isZero())
    return {};
  APInt lv = *l, rv = *r;
  matchWidth(lv, rv);
  // srem: sign follows dividend.
  return makeAttr(getContext(), lv.srem(rv));
}

OpFoldResult ModIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r || r->isZero())
    return {};
  APInt lv = *l, rv = *r;
  matchWidth(lv, rv);
  APInt rem = lv.srem(rv);
  // mod: always non-negative, pairs with floordiv.
  if (!rem.isZero() && (lv.isNegative() != rv.isNegative()))
    rem += rv;
  return makeAttr(getContext(), rem);
}

OpFoldResult PowIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r)
    return {};
  APInt base = *l, exp = *r;
  if (exp.isNegative())
    return {};
  // Guard against huge results.
  if (exp.getSignificantBits() > 16)
    return {};
  unsigned e = (unsigned)exp.getZExtValue();
  if (e == 0)
    return makeAttr(getContext(), APInt(2, 1));
  // Binary exponentiation.
  APInt result(base.getBitWidth() + 1, 1, /*isSigned=*/true);
  APInt b = base.sext(result.getBitWidth());
  for (unsigned i = 0; i < e; ++i) {
    unsigned w = result.getSignificantBits() + b.getSignificantBits();
    result = result.sext(w);
    b = b.sext(w);
    result *= b;
  }
  return makeAttr(getContext(), result);
}

OpFoldResult ShlIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r || r->isNegative())
    return {};
  APInt val = *l, shift = *r;
  if (shift.getSignificantBits() > 16)
    return {};
  unsigned k = (unsigned)shift.getZExtValue();
  unsigned w = val.getBitWidth() + k;
  val = val.sext(w);
  val <<= k;
  return makeAttr(getContext(), val);
}

OpFoldResult ShrIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r || r->isNegative())
    return {};
  APInt val = *l, shift = *r;
  if (shift.uge(val.getBitWidth())) {
    // All bits shifted out: 0 for non-negative, -1 for negative.
    APInt result = val.isNegative() ? APInt::getAllOnes(1) : APInt(1, 0);
    return makeAttr(getContext(), result);
  }
  unsigned k = (unsigned)shift.getZExtValue();
  val = val.ashr(k);
  return makeAttr(getContext(), val);
}

OpFoldResult MinIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r)
    return {};
  APInt lv = *l, rv = *r;
  matchWidth(lv, rv);
  return makeAttr(getContext(), lv.slt(rv) ? lv : rv);
}

OpFoldResult MaxIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r)
    return {};
  APInt lv = *l, rv = *r;
  matchWidth(lv, rv);
  return makeAttr(getContext(), lv.sgt(rv) ? lv : rv);
}

// Integer unary folds

OpFoldResult NegIOp::fold(FoldAdaptor adaptor) {
  auto v = getInt(adaptor.getInput());
  if (!v)
    return {};
  APInt val = *v;
  val = val.sext(val.getBitWidth() + 1);
  return makeAttr(getContext(), -val);
}

OpFoldResult AbsIOp::fold(FoldAdaptor adaptor) {
  auto v = getInt(adaptor.getInput());
  if (!v)
    return {};
  APInt val = *v;
  val = val.sext(val.getBitWidth() + 1);
  if (val.isNegative())
    val = -val;
  return makeAttr(getContext(), val);
}

// Integer comparison fold

OpFoldResult CmpIOp::fold(FoldAdaptor adaptor) {
  auto l = getInt(adaptor.getLhs()), r = getInt(adaptor.getRhs());
  if (!l || !r)
    return {};
  APInt lv = *l, rv = *r;
  matchWidth(lv, rv);
  bool result;
  switch (getPredicate()) {
  case Predicate::EQ: result = lv == rv; break;
  case Predicate::NE: result = lv != rv; break;
  case Predicate::LT: result = lv.slt(rv); break;
  case Predicate::LE: result = lv.sle(rv); break;
  case Predicate::GT: result = lv.sgt(rv); break;
  case Predicate::GE: result = lv.sge(rv); break;
  }
  auto boolTy = IntegerType::get(getContext(), 1);
  return IntegerAttr::get(boolTy, result ? 1 : 0);
}

// Conversion folds

OpFoldResult ExtSIOp::fold(FoldAdaptor adaptor) {
  auto v = getInt(adaptor.getInput());
  if (!v)
    return {};
  // Signed interpretation: the APInt is already in two's complement, just
  // re-wrap at the same width (makeAttr will minimize).
  return makeAttr(getContext(), *v);
}

OpFoldResult ExtUIOp::fold(FoldAdaptor adaptor) {
  auto v = getInt(adaptor.getInput());
  if (!v)
    return {};
  // Unsigned interpretation: zero-extend so the value is non-negative.
  APInt val = *v;
  val = val.zext(val.getBitWidth() + 1);
  return makeAttr(getContext(), val);
}

OpFoldResult TruncIOp::fold(FoldAdaptor adaptor) {
  auto v = getInt(adaptor.getInput());
  if (!v)
    return {};
  auto resultType = cast<IntegerType>(getResult().getType());
  unsigned width = resultType.getWidth();
  APInt val = v->sextOrTrunc(width);
  return IntegerAttr::get(resultType, val);
}

OpFoldResult IndexCastOp::fold(FoldAdaptor adaptor) {
  auto v = getInt(adaptor.getInput());
  if (!v)
    return {};
  return makeAttr(getContext(), *v);
}

OpFoldResult ToIndexOp::fold(FoldAdaptor adaptor) {
  // Try constant attribute from fold framework.
  auto v = getInt(adaptor.getInput());
  // Also try matching the input directly as an ap.constant op.
  if (!v) {
    if (auto constOp = getInput().getDefiningOp<ConstantOp>())
      v = constOp.getValue();
  }
  if (!v)
    return {};
  APInt val = *v;
  if (val.isNegative()) {
    emitError("cannot convert negative integer to index");
    return {};
  }
  // IndexType requires APInt to be exactly kInternalStorageBitWidth (64) bits.
  if (val.getActiveBits() > IndexType::kInternalStorageBitWidth)
    return {};
  val = val.zextOrTrunc(IndexType::kInternalStorageBitWidth);
  auto indexTy = IndexType::get(getContext());
  return IntegerAttr::get(indexTy, val);
}

// ap.to_index canonicalization: fold ap.to_index(ap.constant N) to
// arith.constant N : index.
void ToIndexOp::getCanonicalizationPatterns(RewritePatternSet &patterns,
                                            MLIRContext *context) {
  struct FoldToIndexOfConstant : public OpRewritePattern<ToIndexOp> {
    using OpRewritePattern::OpRewritePattern;
    LogicalResult matchAndRewrite(ToIndexOp op,
                                  PatternRewriter &rewriter) const override {
      auto constOp = op.getInput().getDefiningOp<ConstantOp>();
      if (!constOp)
        return failure();
      APInt val = constOp.getValue();
      if (val.isNegative())
        return failure();
      if (val.getActiveBits() > IndexType::kInternalStorageBitWidth)
        return failure();
      rewriter.replaceOpWithNewOp<arith::ConstantIndexOp>(
          op, val.getZExtValue());
      return success();
    }
  };
  patterns.add<FoldToIndexOfConstant>(context);
}

// ap.constrain: custom parsing and printing.
//
// Syntax: ap.constrain %input, {%v0, %v1}, [%lo0, %hi0], [%lo1, %hi1] : !ap.int

ParseResult ConstrainOp::parse(OpAsmParser &parser, OperationState &result) {
  OpAsmParser::UnresolvedOperand input;
  if (parser.parseOperand(input))
    return failure();

  SmallVector<OpAsmParser::UnresolvedOperand> exactValues;
  SmallVector<OpAsmParser::UnresolvedOperand> rangeBounds;

  // Parse comma-separated constraint specs: {v, v, ...} and [lo, hi].
  while (succeeded(parser.parseOptionalComma())) {
    if (succeeded(parser.parseOptionalLBrace())) {
      // Exact values: {v0, v1, ...}
      if (parser.parseOperandList(exactValues) || parser.parseRBrace())
        return failure();
    } else if (succeeded(parser.parseOptionalLSquare())) {
      // Range: [lo, hi]
      OpAsmParser::UnresolvedOperand lo, hi;
      if (parser.parseOperand(lo) || parser.parseComma() ||
          parser.parseOperand(hi) || parser.parseRSquare())
        return failure();
      rangeBounds.push_back(lo);
      rangeBounds.push_back(hi);
    } else {
      return parser.emitError(parser.getCurrentLocation(),
                              "expected '{' or '['");
    }
  }

  Type intTy;
  if (parser.parseColon() || parser.parseType(intTy))
    return failure();

  if (parser.resolveOperand(input, intTy, result.operands))
    return failure();
  if (parser.resolveOperands(exactValues, intTy, result.operands))
    return failure();
  if (parser.resolveOperands(rangeBounds, intTy, result.operands))
    return failure();

  result.addAttribute(
      ConstrainOp::getOperandSegmentSizeAttr(),
      parser.getBuilder().getDenseI32ArrayAttr(
          {1, static_cast<int32_t>(exactValues.size()),
           static_cast<int32_t>(rangeBounds.size())}));
  result.addTypes(intTy);
  return success();
}

void ConstrainOp::print(OpAsmPrinter &printer) {
  printer << ' ' << getInput();
  if (!getExactValues().empty()) {
    printer << ", {";
    llvm::interleaveComma(getExactValues(), printer);
    printer << '}';
  }
  for (unsigned i = 0; i < getRangeBounds().size(); i += 2) {
    printer << ", [" << getRangeBounds()[i] << ", "
            << getRangeBounds()[i + 1] << ']';
  }
  printer << " : " << getResult().getType();
}

// Real fold helpers

static std::optional<std::pair<APInt, APInt>> getRational(Attribute attr) {
  if (auto ratAttr = dyn_cast_or_null<RationalAttr>(attr))
    return std::make_pair(ratAttr.getNumerator(), ratAttr.getDenominator());
  return std::nullopt;
}

// Extend all four APInts (two rationals) to a common width suitable for
// cross-multiplication.
static void matchRationalWidth(APInt &an, APInt &ad, APInt &bn, APInt &bd) {
  unsigned w = std::max({an.getBitWidth(), ad.getBitWidth(),
                         bn.getBitWidth(), bd.getBitWidth()}) *
                   2 +
               1;
  an = an.sext(w);
  ad = ad.sext(w);
  bn = bn.sext(w);
  bd = bd.sext(w);
}

// Real binary folds

OpFoldResult AddROp::fold(FoldAdaptor adaptor) {
  auto l = getRational(adaptor.getLhs()), r = getRational(adaptor.getRhs());
  if (!l || !r)
    return {};
  auto [an, ad] = *l;
  auto [bn, bd] = *r;
  matchRationalWidth(an, ad, bn, bd);
  // a/b + c/d = (a*d + b*c) / (b*d)
  return makeRationalAttr(getContext(), an * bd + ad * bn, ad * bd);
}

OpFoldResult SubROp::fold(FoldAdaptor adaptor) {
  auto l = getRational(adaptor.getLhs()), r = getRational(adaptor.getRhs());
  if (!l || !r)
    return {};
  auto [an, ad] = *l;
  auto [bn, bd] = *r;
  matchRationalWidth(an, ad, bn, bd);
  return makeRationalAttr(getContext(), an * bd - ad * bn, ad * bd);
}

OpFoldResult MulROp::fold(FoldAdaptor adaptor) {
  auto l = getRational(adaptor.getLhs()), r = getRational(adaptor.getRhs());
  if (!l || !r)
    return {};
  auto [an, ad] = *l;
  auto [bn, bd] = *r;
  matchRationalWidth(an, ad, bn, bd);
  return makeRationalAttr(getContext(), an * bn, ad * bd);
}

OpFoldResult DivROp::fold(FoldAdaptor adaptor) {
  auto l = getRational(adaptor.getLhs()), r = getRational(adaptor.getRhs());
  if (!l || !r)
    return {};
  auto [an, ad] = *l;
  auto [bn, bd] = *r;
  if (bn.isZero())
    return {};
  matchRationalWidth(an, ad, bn, bd);
  return makeRationalAttr(getContext(), an * bd, ad * bn);
}

OpFoldResult MinROp::fold(FoldAdaptor adaptor) {
  auto l = getRational(adaptor.getLhs()), r = getRational(adaptor.getRhs());
  if (!l || !r)
    return {};
  auto [an, ad] = *l;
  auto [bn, bd] = *r;
  matchRationalWidth(an, ad, bn, bd);
  // a/ad < b/bd iff a*bd < b*ad (denominators positive).
  APInt lhs = an * bd, rhs = bn * ad;
  if (lhs.slt(rhs))
    return makeRationalAttr(getContext(), l->first, l->second);
  return makeRationalAttr(getContext(), r->first, r->second);
}

OpFoldResult MaxROp::fold(FoldAdaptor adaptor) {
  auto l = getRational(adaptor.getLhs()), r = getRational(adaptor.getRhs());
  if (!l || !r)
    return {};
  auto [an, ad] = *l;
  auto [bn, bd] = *r;
  matchRationalWidth(an, ad, bn, bd);
  APInt lhs = an * bd, rhs = bn * ad;
  if (lhs.sgt(rhs))
    return makeRationalAttr(getContext(), l->first, l->second);
  return makeRationalAttr(getContext(), r->first, r->second);
}

// Real unary folds

OpFoldResult NegROp::fold(FoldAdaptor adaptor) {
  auto v = getRational(adaptor.getInput());
  if (!v)
    return {};
  auto [n, d] = *v;
  n = n.sext(n.getBitWidth() + 1);
  return makeRationalAttr(getContext(), -n, d);
}

OpFoldResult AbsROp::fold(FoldAdaptor adaptor) {
  auto v = getRational(adaptor.getInput());
  if (!v)
    return {};
  auto [n, d] = *v;
  n = n.sext(n.getBitWidth() + 1);
  if (n.isNegative())
    n = -n;
  return makeRationalAttr(getContext(), n, d);
}

// powr fold: (a/b)^n

OpFoldResult PowROp::fold(FoldAdaptor adaptor) {
  auto base = getRational(adaptor.getBase());
  auto exp = getInt(adaptor.getExponent());
  if (!base || !exp)
    return {};
  auto [bn, bd] = *base;
  APInt e = *exp;

  // Handle negative exponent: (a/b)^(-n) = (b/a)^n.
  bool negExp = e.isNegative();
  if (negExp) {
    if (bn.isZero())
      return {};
    std::swap(bn, bd);
    // Ensure denominator is positive after swap.
    if (bd.isNegative()) {
      bn = bn.sext(bn.getBitWidth() + 1);
      bn = -bn;
      bd = bd.sext(bd.getBitWidth() + 1);
      bd = -bd;
    }
    e = e.sext(e.getBitWidth() + 1);
    e = -e;
  }

  if (e.getSignificantBits() > 16)
    return {};
  unsigned n = (unsigned)e.getZExtValue();
  if (n == 0)
    return makeRationalAttr(getContext(), APInt(2, 1), APInt(2, 1));

  // Sequential exponentiation.
  APInt rn = bn, rd = bd;
  for (unsigned i = 1; i < n; ++i) {
    unsigned nw = rn.getSignificantBits() + bn.getSignificantBits();
    rn = rn.sext(nw);
    APInt bnExt = bn.sext(nw);
    rn *= bnExt;
    unsigned dw = rd.getSignificantBits() + bd.getSignificantBits();
    rd = rd.sext(dw);
    APInt bdExt = bd.sext(dw);
    rd *= bdExt;
  }
  return makeRationalAttr(getContext(), rn, rd);
}

// cmpr fold

OpFoldResult CmpROp::fold(FoldAdaptor adaptor) {
  auto l = getRational(adaptor.getLhs()), r = getRational(adaptor.getRhs());
  if (!l || !r)
    return {};
  auto [an, ad] = *l;
  auto [bn, bd] = *r;
  matchRationalWidth(an, ad, bn, bd);
  APInt lhs = an * bd, rhs = bn * ad;
  bool result;
  switch (getPredicate()) {
  case Predicate::EQ: result = lhs == rhs; break;
  case Predicate::NE: result = lhs != rhs; break;
  case Predicate::LT: result = lhs.slt(rhs); break;
  case Predicate::LE: result = lhs.sle(rhs); break;
  case Predicate::GT: result = lhs.sgt(rhs); break;
  case Predicate::GE: result = lhs.sge(rhs); break;
  }
  auto boolTy = IntegerType::get(getContext(), 1);
  return IntegerAttr::get(boolTy, result ? 1 : 0);
}

// Cross-domain folds

OpFoldResult IntToRealOp::fold(FoldAdaptor adaptor) {
  auto v = getInt(adaptor.getInput());
  if (!v)
    return {};
  return makeRationalAttr(getContext(), *v, APInt(2, 1));
}

OpFoldResult RealToIntOp::fold(FoldAdaptor adaptor) {
  auto v = getRational(adaptor.getInput());
  if (!v)
    return {};
  auto [num, den] = *v;
  matchWidth(num, den);

  APInt q = num.sdiv(den);
  APInt rem = num.srem(den);

  switch (getRoundingMode()) {
  case RoundingMode::Truncate:
    return makeAttr(getContext(), q);
  case RoundingMode::Floor:
    if (!rem.isZero() && (num.isNegative() != den.isNegative()))
      q -= 1;
    return makeAttr(getContext(), q);
  case RoundingMode::Ceil:
    if (!rem.isZero() && (num.isNegative() == den.isNegative()))
      q += 1;
    return makeAttr(getContext(), q);
  case RoundingMode::Nearest: {
    APInt absRem = rem.isNegative() ? (-rem) : rem;
    APInt absDen = den.isNegative() ? (-den) : den;
    unsigned w = std::max(absRem.getBitWidth(), absDen.getBitWidth()) + 1;
    absRem = absRem.zext(w);
    absDen = absDen.zext(w);
    APInt twoRem = absRem << 1;
    if (twoRem.ugt(absDen)) {
      q += num.isNegative() ? -1 : 1;
    } else if (twoRem == absDen) {
      // Tie: round toward +infinity.
      if (!num.isNegative())
        q += 1;
    }
    return makeAttr(getContext(), q);
  }
  }
  llvm_unreachable("unknown rounding mode");
}

// Verifiers

LogicalResult ConstrainOp::verify() {
  if (getExactValues().empty() && getRangeBounds().empty())
    return emitOpError("requires at least one exact value or range");
  if (getRangeBounds().size() % 2 != 0)
    return emitOpError("range bounds must be lo/hi pairs");
  return success();
}

// ap.bits.constant  dense<[bits...]> : !ap.bits

ParseResult BitsConstantOp::parse(OpAsmParser &parser, OperationState &result) {
  if (parser.parseKeyword("dense"))
    return failure();
  if (parser.parseLess())
    return failure();

  auto bitsLoc = parser.getCurrentLocation();
  if (parser.parseLSquare())
    return failure();

  SmallVector<int64_t> bits;
  if (failed(parser.parseOptionalRSquare())) {
    do {
      int64_t bit;
      if (parser.parseInteger(bit))
        return failure();
      if (bit != 0 && bit != 1)
        return parser.emitError(parser.getCurrentLocation(),
                                "expected 0 or 1");
      bits.push_back(bit);
    } while (succeeded(parser.parseOptionalComma()));
    if (parser.parseRSquare())
      return failure();
  }

  if (parser.parseGreater())
    return failure();

  unsigned width = bits.size();
  if (width == 0)
    return parser.emitError(bitsLoc,
                            "bitvector must have at least one bit");

  // Convert bits (MSB-first) to APInt.
  APInt value(width, 0);
  for (unsigned i = 0; i < width; ++i) {
    if (bits[i])
      value.setBit(width - 1 - i);
  }

  Type resultType;
  if (parser.parseColon() || parser.parseType(resultType))
    return failure();

  auto intType = IntegerType::get(parser.getContext(), width);
  result.addAttribute("value", IntegerAttr::get(intType, value));
  result.addTypes(resultType);
  return success();
}

void BitsConstantOp::print(OpAsmPrinter &printer) {
  APInt val = getValue();
  unsigned width = val.getBitWidth();
  printer << " dense<[";
  for (unsigned i = 0; i < width; ++i) {
    if (i > 0)
      printer << ", ";
    printer << (val[width - 1 - i] ? 1 : 0);
  }
  printer << "]> : " << getType();
}

OpFoldResult BitsConstantOp::fold(FoldAdaptor adaptor) {
  return getValueAttr();
}

// to_static(from_static(%x)) -> %x when the types match.
OpFoldResult BitsToStaticOp::fold(FoldAdaptor adaptor) {
  if (auto fromStatic = getInput().getDefiningOp<BitsFromStaticOp>()) {
    if (fromStatic.getInput().getType() == getResult().getType())
      return fromStatic.getInput();
  }
  return {};
}

// from_static(to_static(%x)) -> %x.
OpFoldResult BitsFromStaticOp::fold(FoldAdaptor adaptor) {
  if (auto toStatic = getInput().getDefiningOp<BitsToStaticOp>())
    return toStatic.getInput();
  return {};
}

// Concat verifier

LogicalResult BitsConcatOp::verify() {
  if (getInputs().empty())
    return emitOpError("requires 1 or more operands");
  return success();
}

#define GET_OP_CLASSES
#include "slkit/Dialect/AP/AP.cpp.inc"
