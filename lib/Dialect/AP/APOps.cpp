#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APTypes.h"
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

ParseResult RConstantOp::parse(OpAsmParser &parser, OperationState &result) {
  // Parse numerator.
  bool numNeg = succeeded(parser.parseOptionalMinus());
  APInt numRaw;
  auto numLoc = parser.getCurrentLocation();
  OptionalParseResult numResult = parser.parseOptionalInteger(numRaw);
  if (!numResult.has_value())
    return parser.emitError(numLoc, "expected integer literal for numerator");
  if (failed(*numResult))
    return failure();

  if (numNeg) {
    numRaw = numRaw.zext(numRaw.getBitWidth() + 1);
    numRaw.negate();
    numRaw = numRaw.trunc(numRaw.getSignificantBits());
  }

  if (parser.parseSlash())
    return failure();

  // Parse denominator.
  bool denNeg = succeeded(parser.parseOptionalMinus());
  APInt denRaw;
  auto denLoc = parser.getCurrentLocation();
  OptionalParseResult denResult = parser.parseOptionalInteger(denRaw);
  if (!denResult.has_value())
    return parser.emitError(denLoc,
                            "expected integer literal for denominator");
  if (failed(*denResult))
    return failure();

  if (denNeg) {
    denRaw = denRaw.zext(denRaw.getBitWidth() + 1);
    denRaw.negate();
    denRaw = denRaw.trunc(denRaw.getSignificantBits());
  }

  Type resultType;
  if (parser.parseColon() || parser.parseType(resultType))
    return failure();

  unsigned numWidth = std::max(numRaw.getBitWidth(), (unsigned)1);
  unsigned denWidth = std::max(denRaw.getBitWidth(), (unsigned)1);
  auto numType = IntegerType::get(parser.getContext(), numWidth);
  auto denType = IntegerType::get(parser.getContext(), denWidth);
  result.addAttribute("numerator", IntegerAttr::get(numType, numRaw));
  result.addAttribute("denominator", IntegerAttr::get(denType, denRaw));
  result.addTypes(resultType);
  return success();
}

void RConstantOp::print(OpAsmPrinter &printer) {
  printer << ' ';
  getNumerator().print(printer.getStream(), /*isSigned=*/true);
  printer << " / ";
  getDenominator().print(printer.getStream(), /*isSigned=*/true);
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
    return makeAttr(getContext(), APInt(1, val.isNegative() ? -1ULL : 0));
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

// Constraint folds

OpFoldResult ConstrainOp::fold(FoldAdaptor adaptor) {
  auto v = getInt(adaptor.getInput());
  if (!v)
    return {};
  APInt val = *v;
  // Check if the constant satisfies all constraint ranges.
  auto resultType = cast<IntType>(getResult().getType());
  ArrayRef<int64_t> bounds = resultType.getConstraintBounds();
  int64_t sval = val.getSExtValue();
  bool satisfied = false;
  for (size_t i = 0; i < bounds.size(); i += 2) {
    if (sval >= bounds[i] && sval <= bounds[i + 1]) {
      satisfied = true;
      break;
    }
  }
  if (!satisfied) {
    SmallString<16> valStr;
    val.toStringSigned(valStr);
    emitError("constant value ")
        << valStr << " does not satisfy constraint " << resultType;
    return {};
  }
  return makeAttr(getContext(), val);
}

OpFoldResult RelaxOp::fold(FoldAdaptor adaptor) {
  auto v = getInt(adaptor.getInput());
  if (!v)
    return {};
  // Relaxing drops constraints; the value is unchanged.
  return makeAttr(getContext(), *v);
}

// Verifiers

LogicalResult ConstrainOp::verify() {
  auto resultType = mlir::cast<IntType>(getResult().getType());
  if (resultType.getConstraintBounds().empty())
    return emitOpError("result type must be constrained");
  return success();
}

LogicalResult RelaxOp::verify() {
  auto resultType = mlir::cast<IntType>(getResult().getType());
  if (!resultType.getConstraintBounds().empty())
    return emitOpError("result type must be unconstrained");
  return success();
}

#define GET_OP_CLASSES
#include "slkit/Dialect/AP/AP.cpp.inc"
