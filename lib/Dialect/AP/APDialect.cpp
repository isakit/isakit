#include "slkit/Dialect/AP/APDialect.h"
#include "slkit/Dialect/AP/APAttributes.h"
#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/DialectImplementation.h"
#include "mlir/Transforms/InliningUtils.h"
#include "llvm/ADT/APInt.h"
#include "llvm/ADT/TypeSwitch.h"

using namespace mlir;
using namespace slkit;
using namespace slkit::ap;

#include "slkit/Dialect/AP/APEnums.cpp.inc"

#define GET_ATTRDEF_CLASSES
#include "slkit/Dialect/AP/APAttributes.cpp.inc"

#define GET_TYPEDEF_CLASSES
#include "slkit/Dialect/AP/APTypes.cpp.inc"

// IntType custom assembly format

Type IntType::parse(AsmParser &parser) {
  auto *ctx = parser.getContext();

  // No '<' means unconstrained.
  if (parser.parseOptionalLess())
    return IntType::get(ctx);

  // '[' means range: !ap.int<[lo, hi]>
  if (!parser.parseOptionalLSquare()) {
    int64_t lo, hi;
    if (parser.parseInteger(lo) || parser.parseComma() ||
        parser.parseInteger(hi) || parser.parseRSquare() ||
        parser.parseGreater())
      return {};
    int64_t values[] = {lo, hi};
    return IntType::get(ctx, /*isRange=*/true, values);
  }

  // Otherwise a set: !ap.int<v1, v2, ...>
  SmallVector<int64_t> values;
  int64_t v;
  if (parser.parseInteger(v))
    return {};
  values.push_back(v);
  while (!parser.parseOptionalComma()) {
    if (parser.parseInteger(v))
      return {};
    values.push_back(v);
  }
  if (parser.parseGreater())
    return {};
  return IntType::get(ctx, /*isRange=*/false, values);
}

void IntType::print(AsmPrinter &printer) const {
  if (!isConstrained())
    return;

  printer << '<';
  if (isRange()) {
    printer << '[' << getRangeLo() << ", " << getRangeHi() << ']';
  } else {
    llvm::interleaveComma(getValues(), printer.getStream());
  }
  printer << '>';
}

// BitsType custom assembly format

Type BitsType::parse(AsmParser &parser) {
  auto *ctx = parser.getContext();

  if (parser.parseOptionalLess())
    return BitsType::get(ctx, 0);

  int64_t width;
  if (parser.parseInteger(width) || parser.parseGreater())
    return {};
  return BitsType::get(ctx, width);
}

void BitsType::print(AsmPrinter &printer) const {
  if (!isConstrained())
    return;
  printer << '<' << getWidth() << '>';
}

// RationalAttr helpers

// Parse an optionally-negative arbitrary-precision integer.
static ParseResult parseSignedAPInt(AsmParser &parser, APInt &result) {
  bool negative = succeeded(parser.parseOptionalMinus());
  if (failed(*parser.parseOptionalInteger(result)))
    return failure();
  if (negative) {
    result = result.zext(result.getBitWidth() + 1);
    result.negate();
    result = result.trunc(result.getSignificantBits());
  }
  return success();
}

RationalAttr slkit::ap::makeRationalAttr(MLIRContext *ctx, APInt num,
                                          APInt den) {
  // Extend to common width for arithmetic.
  unsigned w = std::max(num.getBitWidth(), den.getBitWidth()) + 1;
  num = num.sext(w);
  den = den.sext(w);

  // Ensure denominator is positive.
  if (den.isNegative()) {
    num = -num;
    den = -den;
  }

  // Reduce by GCD.
  APInt absNum = num.isNegative() ? (-num) : num;
  APInt g = llvm::APIntOps::GreatestCommonDivisor(absNum, den);
  if (g.ugt(1)) {
    num = num.sdiv(g);
    den = den.sdiv(g);
  }

  // Truncate to minimum significant bits.
  unsigned numBits = num.getSignificantBits();
  unsigned denBits = den.getSignificantBits();
  num = num.trunc(numBits);
  den = den.trunc(denBits);
  return RationalAttr::get(ctx, num, den);
}

// RationalAttr: #ap.rational<num / den>

Attribute RationalAttr::parse(AsmParser &parser, Type odsType) {
  if (parser.parseLess())
    return {};

  APInt num, den;
  if (parseSignedAPInt(parser, num) || parser.parseSlash() ||
      parseSignedAPInt(parser, den) || parser.parseGreater())
    return {};

  return makeRationalAttr(parser.getContext(), num, den);
}

void RationalAttr::print(AsmPrinter &printer) const {
  printer << '<';
  getNumerator().print(printer.getStream(), /*isSigned=*/true);
  printer << " / ";
  getDenominator().print(printer.getStream(), /*isSigned=*/true);
  printer << '>';
}

LogicalResult
RationalAttr::verify(function_ref<InFlightDiagnostic()> emitError,
                     APInt numerator, APInt denominator) {
  if (denominator.isZero())
    return emitError() << "denominator must not be zero";
  if (denominator.isNegative())
    return emitError() << "denominator must be positive";
  return success();
}

// Dialect

Operation *APDialect::materializeConstant(OpBuilder &builder, Attribute value,
                                           Type type, Location loc) {
  if (auto intAttr = dyn_cast<IntegerAttr>(value)) {
    if (isa<IntType>(type))
      return ConstantOp::create(builder, loc, type, intAttr);
    if (isa<BitsType>(type))
      return BitsConstantOp::create(builder, loc, type, intAttr);
    if (isa<IntegerType>(type))
      return arith::ConstantOp::create(builder, loc, intAttr);
  }
  if (auto ratAttr = dyn_cast<RationalAttr>(value)) {
    if (isa<RealType>(type))
      return RConstantOp::create(builder, loc, type, ratAttr);
  }
  return nullptr;
}

namespace {
struct APInlinerInterface : public DialectInlinerInterface {
  using DialectInlinerInterface::DialectInlinerInterface;
  bool isLegalToInline(Operation *, Region *, bool, IRMapping &) const override {
    return true;
  }
  bool isLegalToInline(Region *, Region *, bool, IRMapping &) const override {
    return true;
  }
};
} // namespace

void APDialect::initialize() {
  addOperations<
#define GET_OP_LIST
#include "slkit/Dialect/AP/AP.cpp.inc"
      >();
  addTypes<
#define GET_TYPEDEF_LIST
#include "slkit/Dialect/AP/APTypes.cpp.inc"
      >();
  addAttributes<
#define GET_ATTRDEF_LIST
#include "slkit/Dialect/AP/APAttributes.cpp.inc"
      >();
  addInterfaces<APInlinerInterface>();
}

#include "slkit/Dialect/AP/APDialect.cpp.inc"
