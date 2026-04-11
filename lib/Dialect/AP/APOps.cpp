#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/OpImplementation.h"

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

// Fold

OpFoldResult ConstantOp::fold(FoldAdaptor adaptor) {
  return getValueAttr();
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
