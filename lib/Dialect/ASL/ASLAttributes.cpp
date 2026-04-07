//===- ASLAttributes.cpp - ASL attribute implementations -------------------===//
//
// This file implements the attributes for the ASL dialect.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Dialect/ASL/ASLAttributes.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/DialectImplementation.h"
#include "llvm/ADT/SmallString.h"
#include "llvm/ADT/TypeSwitch.h"

using namespace mlir;
using namespace aslkit::asl;

//===----------------------------------------------------------------------===//
// TableGen attribute definitions
//===----------------------------------------------------------------------===//

#define GET_ATTRDEF_CLASSES
#include "aslkit/Dialect/ASL/ASLAttributes.cpp.inc"

//===----------------------------------------------------------------------===//
// Attribute registration
//===----------------------------------------------------------------------===//

void ASLDialect::registerAttributes() {
  addAttributes<
#define GET_ATTRDEF_LIST
#include "aslkit/Dialect/ASL/ASLAttributes.cpp.inc"
      >();
}

//===----------------------------------------------------------------------===//
// Normalization
//===----------------------------------------------------------------------===//

void aslkit::asl::normalizeRational(APInt &num, APInt &den) {
  // Widen to at least 64 bits.
  unsigned width = std::max({num.getBitWidth(), den.getBitWidth(), 64u});
  num = num.sext(width);
  den = den.sext(width);

  // Ensure positive denominator.
  if (den.isNegative()) {
    num = -num;
    den = -den;
  }

  // Reduce by GCD.
  APInt absNum = num.isNegative() ? -num : num;
  APInt g = llvm::APIntOps::GreatestCommonDivisor(absNum, den);
  if (g != 0 && g != 1) {
    num = num.sdiv(g);
    den = den.sdiv(g);
  }
}

//===----------------------------------------------------------------------===//
// RationalAttr
//===----------------------------------------------------------------------===//

RationalAttr RationalAttr::getNormalized(MLIRContext *context,
                                         APInt num, APInt den) {
  normalizeRational(num, den);
  return RationalAttr::get(context, std::move(num), std::move(den));
}

Attribute RationalAttr::parse(AsmParser &parser, Type type) {
  APInt num, den;

  if (parser.parseLess())
    return {};

  auto loc = parser.getCurrentLocation();
  auto numResult = parser.parseOptionalInteger(num);
  if (!numResult.has_value() || failed(*numResult)) {
    parser.emitError(loc, "expected integer numerator");
    return {};
  }

  // Check for optional "/ denominator".
  if (succeeded(parser.parseOptionalSlash())) {
    loc = parser.getCurrentLocation();
    auto denResult = parser.parseOptionalInteger(den);
    if (!denResult.has_value() || failed(*denResult)) {
      parser.emitError(loc, "expected integer denominator");
      return {};
    }
  } else {
    den = APInt(64, 1);
  }

  if (parser.parseGreater())
    return {};

  return RationalAttr::getNormalized(parser.getContext(), num, den);
}

void RationalAttr::print(AsmPrinter &printer) const {
  printer << "<";
  llvm::SmallString<32> numStr;
  getNumerator().toStringSigned(numStr);
  printer << numStr;

  APInt one(getDenominator().getBitWidth(), 1);
  if (getDenominator() != one) {
    printer << " / ";
    llvm::SmallString<32> denStr;
    getDenominator().toStringSigned(denStr);
    printer << denStr;
  }
  printer << ">";
}

LogicalResult
RationalAttr::verify(function_ref<InFlightDiagnostic()> emitError,
                     APInt numerator, APInt denominator) {
  if (denominator == 0) {
    return emitError() << "rational denominator must not be zero";
  }
  return success();
}
