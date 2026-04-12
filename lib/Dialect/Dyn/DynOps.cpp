#include "slkit/Dialect/Dyn/DynOps.h"
#include "slkit/Dialect/Dyn/DynTypes.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/OpImplementation.h"
#include "llvm/ADT/SmallVector.h"

using namespace slkit;
using namespace slkit::dyn;
using namespace mlir;

// dyn.constant  dense<[bits...]> : !dyn.bits

ParseResult ConstantOp::parse(OpAsmParser &parser, OperationState &result) {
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

void ConstantOp::print(OpAsmPrinter &printer) {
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

OpFoldResult ConstantOp::fold(FoldAdaptor adaptor) { return getValueAttr(); }

// to_static(from_static(%x)) -> %x when the types match.
OpFoldResult ToStaticOp::fold(FoldAdaptor adaptor) {
  if (auto fromStatic = getInput().getDefiningOp<FromStaticOp>()) {
    if (fromStatic.getInput().getType() == getResult().getType())
      return fromStatic.getInput();
  }
  return {};
}

// from_static(to_static(%x)) -> %x.
OpFoldResult FromStaticOp::fold(FoldAdaptor adaptor) {
  if (auto toStatic = getInput().getDefiningOp<ToStaticOp>())
    return toStatic.getInput();
  return {};
}

// Concat verifier (SameOperandsAndResultType handles this for other variadic ops)

LogicalResult ConcatOp::verify() {
  if (getInputs().empty())
    return emitOpError("requires 1 or more operands");
  return success();
}

#define GET_OP_CLASSES
#include "slkit/Dialect/Dyn/Dyn.cpp.inc"
