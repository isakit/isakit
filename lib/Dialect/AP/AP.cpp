//===- AP.cpp - Arbitrary-precision values --------------------------------===//
//
// Folding computes with the arithmetic in Arith.h and gives up when an operand
// or a result exceeds maxFoldBits.
//
//===----------------------------------------------------------------------===//

#include "isakit/Dialect/AP/AP.h"
#include "isakit/Dialect/AP/Arith.h"

#include "mlir/IR/Builders.h"
#include "mlir/IR/DialectImplementation.h"
#include "mlir/IR/Matchers.h"
#include "mlir/IR/PatternMatch.h"
#include "mlir/Transforms/InliningUtils.h"
#include "llvm/ADT/TypeSwitch.h"

using namespace mlir;
using namespace isakit::ap;
using namespace isakit::ap::num;
using llvm::APInt;

#include "isakit/Dialect/AP/APDialect.cpp.inc"
#include "isakit/Dialect/AP/APEnums.cpp.inc"

#define GET_TYPEDEF_CLASSES
#include "isakit/Dialect/AP/APTypes.cpp.inc"

#define GET_ATTRDEF_CLASSES
#include "isakit/Dialect/AP/APAttributes.cpp.inc"

namespace {
/// Allows every operation of the dialect to be inlined.
struct APInlinerInterface : public DialectInlinerInterface {
  using DialectInlinerInterface::DialectInlinerInterface;

  bool isLegalToInline(Operation *, Region *, bool,
                       IRMapping &) const override {
    return true;
  }
};
} // namespace

void APDialect::initialize() {
  addTypes<
#define GET_TYPEDEF_LIST
#include "isakit/Dialect/AP/APTypes.cpp.inc"
      >();
  addAttributes<
#define GET_ATTRDEF_LIST
#include "isakit/Dialect/AP/APAttributes.cpp.inc"
      >();
  addOperations<
#define GET_OP_LIST
#include "isakit/Dialect/AP/APOps.cpp.inc"
      >();
  addInterfaces<APInlinerInterface>();
}

/// The largest number of bits a folded result may have.
static constexpr unsigned maxFoldBits = 1 << 16;

//===----------------------------------------------------------------------===//
// Attributes
//===----------------------------------------------------------------------===//

IntAttr IntAttr::get(MLIRContext *context, const APInt &value) {
  return Base::get(context, normalize(value));
}

static ParseResult parseInteger(AsmParser &parser, APInt &value) {
  OptionalParseResult result = parser.parseOptionalInteger(value);
  if (!result.has_value())
    return parser.emitError(parser.getCurrentLocation(), "expected integer");
  return *result;
}

Attribute IntAttr::parse(AsmParser &parser, Type) {
  APInt value;
  if (parser.parseLess() || parseInteger(parser, value) ||
      parser.parseGreater())
    return {};
  return IntAttr::get(parser.getContext(), value);
}

void IntAttr::print(AsmPrinter &printer) const {
  printer << "<";
  getValue().print(printer.getStream(), true);
  printer << ">";
}

RealAttr RealAttr::get(MLIRContext *context, const APInt &numerator,
                       const APInt &denominator) {
  Rational value = rational(numerator, denominator);
  return Base::get(context, value.numerator, value.denominator);
}

/// Parses a rational written as an integer, optionally followed by a slash and
/// a positive denominator.
static ParseResult parseRational(AsmParser &parser, APInt &numerator,
                                 APInt &denominator) {
  if (parseInteger(parser, numerator))
    return failure();
  denominator = APInt(2, 1);
  if (succeeded(parser.parseOptionalSlash())) {
    SMLoc loc = parser.getCurrentLocation();
    if (parseInteger(parser, denominator))
      return failure();
    if (denominator.isZero() || denominator.isNegative())
      return parser.emitError(loc, "expected a positive denominator");
  }
  return success();
}

static void printRational(raw_ostream &os, RealAttr value) {
  value.getNumerator().print(os, true);
  if (!value.getDenominator().isOne()) {
    os << "/";
    value.getDenominator().print(os, true);
  }
}

Attribute RealAttr::parse(AsmParser &parser, Type) {
  APInt numerator, denominator;
  if (parser.parseLess() || parseRational(parser, numerator, denominator) ||
      parser.parseGreater())
    return {};
  return RealAttr::get(parser.getContext(), numerator, denominator);
}

void RealAttr::print(AsmPrinter &printer) const {
  printer << "<";
  printRational(printer.getStream(), *this);
  printer << ">";
}

/// Parses a bitvector written as an integer and the width, `10 : i4`. A
/// negative integer gives its two's complement.
static ParseResult parseBits(AsmParser &parser, APInt &bits) {
  APInt value;
  IntegerType type;
  SMLoc loc = parser.getCurrentLocation();
  if (parseInteger(parser, value) || parser.parseColonType(type))
    return failure();
  if (!type.isSignless())
    return parser.emitError(loc, "expected a signless integer type");
  unsigned width = type.getWidth();
  bool fits = value.isNegative() ? value.getSignificantBits() <= width
                                 : value.getActiveBits() <= width;
  if (!fits)
    return parser.emitError(loc, "value does not fit in ") << type;
  bits =
      value.isNegative() ? value.sextOrTrunc(width) : value.zextOrTrunc(width);
  return success();
}

static void printBits(AsmPrinter &printer, const APInt &bits) {
  bits.print(printer.getStream(), false);
  printer << " : i" << bits.getBitWidth();
}

Attribute BitsAttr::parse(AsmParser &parser, Type) {
  APInt bits;
  if (parser.parseLess() || parseBits(parser, bits) || parser.parseGreater())
    return {};
  return BitsAttr::get(parser.getContext(), bits);
}

void BitsAttr::print(AsmPrinter &printer) const {
  printer << "<";
  printBits(printer, getValue());
  printer << ">";
}

Operation *APDialect::materializeConstant(OpBuilder &builder, Attribute value,
                                          Type type, Location loc) {
  if (auto attr = dyn_cast<IntAttr>(value); attr && isa<IntType>(type))
    return IntConstantOp::create(builder, loc, attr);
  if (auto attr = dyn_cast<RealAttr>(value); attr && isa<RealType>(type))
    return RealConstantOp::create(builder, loc, attr);
  if (auto attr = dyn_cast<BitsAttr>(value); attr && isa<BitsType>(type))
    return BitsConstantOp::create(builder, loc, attr);
  if (auto attr = dyn_cast<IntegerAttr>(value); attr && type.isInteger(1))
    return arith::ConstantOp::create(builder, loc, cast<TypedAttr>(attr));
  return nullptr;
}

//===----------------------------------------------------------------------===//
// Folding helpers
//===----------------------------------------------------------------------===//

static IntAttr getInt(MLIRContext *context, const APInt &value) {
  return IntAttr::get(context, value);
}

static Attribute getBool(MLIRContext *context, bool value) {
  return BoolAttr::get(context, value);
}

/// Returns the bitvector constant with the given bits.
static Attribute getBits(MLIRContext *context, const APInt &bits) {
  return BitsAttr::get(context, bits);
}

static std::optional<APInt> intValue(Attribute attr) {
  if (auto value = dyn_cast_if_present<IntAttr>(attr))
    return value.getValue();
  return std::nullopt;
}

static std::optional<APInt> bitsValue(Attribute attr) {
  if (auto value = dyn_cast_if_present<BitsAttr>(attr))
    return value.getValue();
  return std::nullopt;
}

static bool isIntConstant(Attribute attr, int64_t value) {
  std::optional<APInt> v = intValue(attr);
  return v && compare(*v, APInt(64, value, true)) == 0;
}

/// Returns whether a value is small enough to take part in folding.
static bool foldable(const APInt &value) {
  return value.getBitWidth() <= maxFoldBits;
}

/// Folds a binary integer operation on constants.
template <typename Fn>
static OpFoldResult foldIntBinary(MLIRContext *context, Attribute lhs,
                                  Attribute rhs, Fn fn) {
  std::optional<APInt> a = intValue(lhs), b = intValue(rhs);
  if (!a || !b || !foldable(*a) || !foldable(*b))
    return {};
  std::optional<APInt> result = fn(*a, *b);
  if (!result || !foldable(normalize(*result)))
    return {};
  return getInt(context, *result);
}

/// Folds a binary bitvector operation on constants of equal width.
template <typename Fn>
static OpFoldResult foldBitsBinary(MLIRContext *context, Attribute lhs,
                                   Attribute rhs, Fn fn) {
  std::optional<APInt> a = bitsValue(lhs), b = bitsValue(rhs);
  if (!a || !b || a->getBitWidth() != b->getBitWidth() || !foldable(*a))
    return {};
  return getBits(context, fn(*a, *b));
}

static std::optional<Rational> realValue(Attribute attr) {
  if (auto value = dyn_cast_if_present<RealAttr>(attr))
    return Rational{value.getNumerator(), value.getDenominator()};
  return std::nullopt;
}

static Attribute getReal(MLIRContext *context, const Rational &value) {
  return RealAttr::get(context, value.numerator, value.denominator);
}

static bool foldable(const Rational &value) {
  return bitWidth(value) <= maxFoldBits;
}

template <typename Fn>
static OpFoldResult foldRealBinary(MLIRContext *context, Attribute lhs,
                                   Attribute rhs, Fn fn) {
  std::optional<Rational> a = realValue(lhs), b = realValue(rhs);
  if (!a || !b || !foldable(*a) || !foldable(*b))
    return {};
  std::optional<Rational> result = fn(*a, *b);
  if (!result || !foldable(*result))
    return {};
  return getReal(context, *result);
}

//===----------------------------------------------------------------------===//
// Integer operations
//===----------------------------------------------------------------------===//

ParseResult IntConstantOp::parse(OpAsmParser &parser, OperationState &result) {
  APInt value;
  if (parseInteger(parser, value) ||
      parser.parseOptionalAttrDict(result.attributes))
    return failure();
  result.addAttribute("value", IntAttr::get(parser.getContext(), value));
  result.addTypes(IntType::get(parser.getContext()));
  return success();
}

void IntConstantOp::print(OpAsmPrinter &printer) {
  printer << " ";
  getValue().getValue().print(printer.getStream(), true);
  printer.printOptionalAttrDict((*this)->getAttrs(), {"value"});
}

OpFoldResult IntConstantOp::fold(FoldAdaptor) { return getValueAttr(); }

OpFoldResult IntAddOp::fold(FoldAdaptor adaptor) {
  if (isIntConstant(adaptor.getRhs(), 0))
    return getLhs();
  return foldIntBinary(getContext(), adaptor.getLhs(), adaptor.getRhs(),
                       [](const APInt &a, const APInt &b) {
                         return std::optional<APInt>(add(a, b));
                       });
}

OpFoldResult IntSubOp::fold(FoldAdaptor adaptor) {
  if (isIntConstant(adaptor.getRhs(), 0))
    return getLhs();
  if (getLhs() == getRhs())
    return getInt(getContext(), APInt(1, 0));
  return foldIntBinary(getContext(), adaptor.getLhs(), adaptor.getRhs(),
                       [](const APInt &a, const APInt &b) {
                         return std::optional<APInt>(sub(a, b));
                       });
}

OpFoldResult IntMulOp::fold(FoldAdaptor adaptor) {
  if (isIntConstant(adaptor.getRhs(), 1))
    return getLhs();
  if (isIntConstant(adaptor.getRhs(), 0))
    return adaptor.getRhs();
  return foldIntBinary(getContext(), adaptor.getLhs(), adaptor.getRhs(),
                       [](const APInt &a, const APInt &b) {
                         return std::optional<APInt>(mul(a, b));
                       });
}

OpFoldResult IntNegOp::fold(FoldAdaptor adaptor) {
  if (auto neg = getOperand().getDefiningOp<IntNegOp>())
    return neg.getOperand();
  if (std::optional<APInt> a = intValue(adaptor.getOperand()))
    if (foldable(*a))
      return getInt(getContext(), neg(*a));
  return {};
}

OpFoldResult IntDivOp::fold(FoldAdaptor adaptor) {
  if (isIntConstant(adaptor.getRhs(), 1))
    return getLhs();
  return foldIntBinary(
      getContext(), adaptor.getLhs(), adaptor.getRhs(),
      [](const APInt &a, const APInt &b) { return div(a, b); });
}

OpFoldResult IntFDivOp::fold(FoldAdaptor adaptor) {
  if (isIntConstant(adaptor.getRhs(), 1))
    return getLhs();
  return foldIntBinary(
      getContext(), adaptor.getLhs(), adaptor.getRhs(),
      [](const APInt &a, const APInt &b) { return fdiv(a, b); });
}

OpFoldResult IntModOp::fold(FoldAdaptor adaptor) {
  return foldIntBinary(
      getContext(), adaptor.getLhs(), adaptor.getRhs(),
      [](const APInt &a, const APInt &b) { return mod(a, b); });
}

OpFoldResult IntPowOp::fold(FoldAdaptor adaptor) {
  if (isIntConstant(adaptor.getRhs(), 1))
    return getLhs();
  return foldIntBinary(
      getContext(), adaptor.getLhs(), adaptor.getRhs(),
      [](const APInt &a, const APInt &b) { return pow(a, b, maxFoldBits); });
}

OpFoldResult IntShlOp::fold(FoldAdaptor adaptor) {
  if (isIntConstant(adaptor.getRhs(), 0))
    return getLhs();
  return foldIntBinary(
      getContext(), adaptor.getLhs(), adaptor.getRhs(),
      [](const APInt &a, const APInt &b) { return shl(a, b, maxFoldBits); });
}

OpFoldResult IntShrOp::fold(FoldAdaptor adaptor) {
  if (isIntConstant(adaptor.getRhs(), 0))
    return getLhs();
  return foldIntBinary(
      getContext(), adaptor.getLhs(), adaptor.getRhs(),
      [](const APInt &a, const APInt &b) { return shr(a, b); });
}

OpFoldResult IntCmpOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return getBool(getContext(), evaluate(getPredicate(), 0));
  std::optional<APInt> a = intValue(adaptor.getLhs());
  std::optional<APInt> b = intValue(adaptor.getRhs());
  if (!a || !b || !foldable(*a) || !foldable(*b))
    return {};
  return getBool(getContext(), evaluate(getPredicate(), compare(*a, *b)));
}

OpFoldResult IntExtractOp::fold(FoldAdaptor adaptor) {
  std::optional<APInt> value = intValue(adaptor.getValue());
  std::optional<APInt> lo = intValue(adaptor.getLo());
  std::optional<APInt> width = intValue(adaptor.getWidth());
  if (!value || !lo || !width || !foldable(*value))
    return {};
  std::optional<APInt> bits = intExtract(*value, *lo, *width, maxFoldBits);
  if (!bits)
    return {};
  return getBits(getContext(), *bits);
}

OpFoldResult IntMinOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return getLhs();
  return foldIntBinary(
      getContext(), adaptor.getLhs(), adaptor.getRhs(),
      [](const APInt &a, const APInt &b) { return std::optional(min(a, b)); });
}

OpFoldResult IntMaxOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return getLhs();
  return foldIntBinary(
      getContext(), adaptor.getLhs(), adaptor.getRhs(),
      [](const APInt &a, const APInt &b) { return std::optional(max(a, b)); });
}

OpFoldResult IntAbsOp::fold(FoldAdaptor adaptor) {
  if (std::optional<APInt> a = intValue(adaptor.getOperand()))
    if (foldable(*a))
      return getInt(getContext(), absolute(*a));
  return {};
}

OpFoldResult IntFloorLog2Op::fold(FoldAdaptor adaptor) {
  std::optional<APInt> a = intValue(adaptor.getOperand());
  if (!a || !foldable(*a))
    return {};
  std::optional<APInt> result = floorLog2(*a);
  if (!result)
    return {};
  return getInt(getContext(), *result);
}

ParseResult IntAssumeOp::parse(OpAsmParser &parser, OperationState &result) {
  OpAsmParser::UnresolvedOperand value;
  SmallVector<OpAsmParser::UnresolvedOperand> bounds;
  auto parseRange = [&]() -> ParseResult {
    OpAsmParser::UnresolvedOperand lower, upper;
    if (parser.parseOperand(lower) || parser.parseKeyword("to") ||
        parser.parseOperand(upper))
      return failure();
    bounds.push_back(lower);
    bounds.push_back(upper);
    return success();
  };
  Type type = IntType::get(parser.getContext());
  if (parser.parseOperand(value) || parser.parseKeyword("in") ||
      parser.parseCommaSeparatedList(OpAsmParser::Delimiter::Square,
                                     parseRange))
    return failure();
  if (succeeded(parser.parseOptionalKeyword("asserted")))
    result.addAttribute(getAssertedAttrName(result.name),
                        parser.getBuilder().getUnitAttr());
  if (parser.parseOptionalAttrDict(result.attributes) ||
      parser.resolveOperand(value, type, result.operands) ||
      parser.resolveOperands(bounds, type, result.operands))
    return failure();
  result.addTypes(type);
  return success();
}

void IntAssumeOp::print(OpAsmPrinter &printer) {
  printer << " " << getValue() << " in [";
  OperandRange bounds = getBounds();
  for (size_t i = 0; i + 1 < bounds.size(); i += 2) {
    if (i)
      printer << ", ";
    printer << bounds[i] << " to " << bounds[i + 1];
  }
  printer << "]";
  if (getAsserted())
    printer << " asserted";
  printer.printOptionalAttrDict((*this)->getAttrs(), {getAssertedAttrName()});
}

LogicalResult IntAssumeOp::verify() {
  if (getBounds().empty() || getBounds().size() % 2)
    return emitOpError("expects at least one range of two bounds");
  return success();
}

OpFoldResult IntAssumeOp::fold(FoldAdaptor adaptor) {
  if (adaptor.getValue())
    return getValue();
  if (auto inner = getValue().getDefiningOp<IntAssumeOp>())
    if (inner.getBounds() == getBounds())
      return getValue();
  return {};
}

//===----------------------------------------------------------------------===//
// Bitvector operations
//===----------------------------------------------------------------------===//

ParseResult BitsConstantOp::parse(OpAsmParser &parser, OperationState &result) {
  APInt bits;
  if (parseBits(parser, bits) ||
      parser.parseOptionalAttrDict(result.attributes))
    return failure();
  result.addAttribute("value", BitsAttr::get(parser.getContext(), bits));
  result.addTypes(BitsType::get(parser.getContext()));
  return success();
}

void BitsConstantOp::print(OpAsmPrinter &printer) {
  printer << " ";
  printBits(printer, getValue().getValue());
  printer.printOptionalAttrDict((*this)->getAttrs(), {"value"});
}

OpFoldResult BitsConstantOp::fold(FoldAdaptor) { return getValueAttr(); }

/// Returns the width operand of a slice when it is known to be a valid width.
/// A violated precondition gives an unspecified result, whose width need not
/// be the operand, so only non-negative widths are forwarded.
static OpFoldResult validWidth(Value width) {
  if (width.getDefiningOp<BitsWidthOp>())
    return width;
  IntAttr attr;
  if (matchPattern(width, m_Constant(&attr)) && !attr.getValue().isNegative())
    return attr;
  return {};
}

/// Returns the width of a bitvector as a constant or as an existing value,
/// when the operation defining it determines it.
static OpFoldResult knownWidth(Value bits) {
  Operation *op = bits.getDefiningOp();
  if (!op)
    return {};
  MLIRContext *context = bits.getContext();
  return TypeSwitch<Operation *, OpFoldResult>(op)
      .Case([&](BitsConstantOp c) -> OpFoldResult {
        unsigned width = c.getValue().getValue().getBitWidth();
        return getInt(context, APInt(32, width));
      })
      .Case([](BitsExtractOp e) { return validWidth(e.getWidth()); })
      .Case<BitsZExtOp, BitsSExtOp, BitsReplicateOp>(
          [](auto e) { return validWidth(e.getWidth()); })
      .Case([](IntExtractOp e) { return validWidth(e.getWidth()); })
      .Case([](BitsAssumeWidthOp a) -> OpFoldResult { return a.getWidth(); })
      .Default([](Operation *) -> OpFoldResult { return {}; });
}

/// Returns the width of a bitvector as a constant, when it is known.
static std::optional<uint64_t> constantWidth(Value bits) {
  OpFoldResult width = knownWidth(bits);
  Attribute attr = dyn_cast_if_present<Attribute>(width);
  if (!attr) {
    if (auto value = dyn_cast_if_present<Value>(width))
      matchPattern(value, m_Constant(&attr));
  }
  std::optional<APInt> w = intValue(attr);
  if (!w)
    return std::nullopt;
  return asSmall(*w, UINT32_MAX);
}

OpFoldResult BitsWidthOp::fold(FoldAdaptor) { return knownWidth(getOperand()); }

namespace {
/// Rewrites the width of the result of an operation into the widths of its
/// operands.
struct ForwardWidth : public OpRewritePattern<BitsWidthOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(BitsWidthOp op,
                                PatternRewriter &rewriter) const override {
    Operation *def = op.getOperand().getDefiningOp();
    if (!def)
      return failure();
    Location loc = op.getLoc();
    Value source;
    if (isa<BitsAddOp, BitsSubOp, BitsAndOp, BitsOrOp, BitsXorOp, BitsNotOp,
            BitsInsertOp, BitsShlOp, BitsLShrOp, BitsAShrOp, BitsRotrOp,
            BitsRotlOp>(def))
      source = def->getOperand(0);
    if (source) {
      rewriter.replaceOpWithNewOp<BitsWidthOp>(op, source);
      return success();
    }
    auto concat = dyn_cast<BitsConcatOp>(def);
    if (!concat)
      return failure();
    Value sum;
    for (Value input : concat.getInputs()) {
      Value width = BitsWidthOp::create(rewriter, loc, input);
      sum =
          sum ? IntAddOp::create(rewriter, loc, sum, width).getResult() : width;
    }
    rewriter.replaceOp(op, sum);
    return success();
  }
};
} // namespace

void BitsWidthOp::getCanonicalizationPatterns(RewritePatternSet &patterns,
                                              MLIRContext *context) {
  patterns.add<ForwardWidth>(context);
}

OpFoldResult BitsAddOp::fold(FoldAdaptor adaptor) {
  return foldBitsBinary(getContext(), adaptor.getLhs(), adaptor.getRhs(),
                        [](const APInt &a, const APInt &b) { return a + b; });
}

OpFoldResult BitsSubOp::fold(FoldAdaptor adaptor) {
  return foldBitsBinary(getContext(), adaptor.getLhs(), adaptor.getRhs(),
                        [](const APInt &a, const APInt &b) { return a - b; });
}

OpFoldResult BitsAndOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return getLhs();
  return foldBitsBinary(getContext(), adaptor.getLhs(), adaptor.getRhs(),
                        [](const APInt &a, const APInt &b) { return a & b; });
}

OpFoldResult BitsOrOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return getLhs();
  return foldBitsBinary(getContext(), adaptor.getLhs(), adaptor.getRhs(),
                        [](const APInt &a, const APInt &b) { return a | b; });
}

OpFoldResult BitsXorOp::fold(FoldAdaptor adaptor) {
  return foldBitsBinary(getContext(), adaptor.getLhs(), adaptor.getRhs(),
                        [](const APInt &a, const APInt &b) { return a ^ b; });
}

OpFoldResult BitsNotOp::fold(FoldAdaptor adaptor) {
  if (auto inner = getOperand().getDefiningOp<BitsNotOp>())
    return inner.getOperand();
  if (std::optional<APInt> a = bitsValue(adaptor.getOperand()))
    if (foldable(*a))
      return getBits(getContext(), ~*a);
  return {};
}

LogicalResult BitsCmpOp::verify() {
  if (getPredicate() != Predicate::eq && getPredicate() != Predicate::ne)
    return emitOpError("expects the predicate eq or ne");
  return success();
}

OpFoldResult BitsCmpOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return getBool(getContext(), evaluate(getPredicate(), 0));
  std::optional<APInt> a = bitsValue(adaptor.getLhs());
  std::optional<APInt> b = bitsValue(adaptor.getRhs());
  if (!a || !b || a->getBitWidth() != b->getBitWidth() || !foldable(*a))
    return {};
  return getBool(getContext(), evaluate(getPredicate(), *a == *b ? 0 : 1));
}

LogicalResult BitsConcatOp::verify() {
  if (getInputs().empty())
    return emitOpError("expects at least one input");
  return success();
}

OpFoldResult BitsConcatOp::fold(FoldAdaptor adaptor) {
  if (getInputs().size() == 1)
    return getInputs()[0];
  std::optional<APInt> result;
  uint64_t width = 0;
  for (Attribute attr : adaptor.getInputs()) {
    std::optional<APInt> bits = bitsValue(attr);
    if (!bits)
      return {};
    width += bits->getBitWidth();
    if (width > maxFoldBits)
      return {};
    result = result ? result->concat(*bits) : *bits;
  }
  return getBits(getContext(), *result);
}

/// Returns the operand of a concatenation occupying exactly the bits
/// `[lo, lo + width)`, when the operand widths are known.
static Value concatOperandAt(BitsConcatOp concat, uint64_t lo, uint64_t width) {
  uint64_t offset = 0;
  for (Value input : llvm::reverse(concat.getInputs())) {
    std::optional<uint64_t> w = constantWidth(input);
    if (!w)
      return {};
    if (offset == lo && *w == width)
      return input;
    offset += *w;
    if (offset > lo)
      return {};
  }
  return {};
}

OpFoldResult BitsExtractOp::fold(FoldAdaptor adaptor) {
  if (isIntConstant(adaptor.getLo(), 0)) {
    auto width = getWidth().getDefiningOp<BitsWidthOp>();
    if (width && width.getOperand() == getInput())
      return getInput();
  }
  if (auto insert = getInput().getDefiningOp<BitsInsertOp>()) {
    std::optional<uint64_t> w = constantWidth(insert.getValue());
    if (insert.getLo() == getLo() && w && isIntConstant(adaptor.getWidth(), *w))
      return insert.getValue();
  }
  if (auto concat = getInput().getDefiningOp<BitsConcatOp>()) {
    std::optional<APInt> lo = intValue(adaptor.getLo());
    std::optional<APInt> width = intValue(adaptor.getWidth());
    std::optional<uint64_t> l = lo ? asSmall(*lo, UINT32_MAX) : std::nullopt;
    std::optional<uint64_t> w =
        width ? asSmall(*width, UINT32_MAX) : std::nullopt;
    if (l && w)
      if (Value operand = concatOperandAt(concat, *l, *w))
        return operand;
  }
  std::optional<APInt> input = bitsValue(adaptor.getInput());
  std::optional<APInt> lo = intValue(adaptor.getLo());
  std::optional<APInt> width = intValue(adaptor.getWidth());
  if (!input || !lo || !width || !foldable(*input))
    return {};
  std::optional<APInt> result = extract(*input, *lo, *width);
  if (!result)
    return {};
  if (result->getBitWidth() == input->getBitWidth())
    return getInput();
  return getBits(getContext(), *result);
}

OpFoldResult BitsInsertOp::fold(FoldAdaptor adaptor) {
  std::optional<APInt> input = bitsValue(adaptor.getInput());
  std::optional<APInt> lo = intValue(adaptor.getLo());
  std::optional<APInt> value = bitsValue(adaptor.getValue());
  if (!input || !lo || !value || !foldable(*input))
    return {};
  std::optional<APInt> result = insert(*input, *lo, *value);
  if (!result)
    return {};
  return getBits(getContext(), *result);
}

/// Folds a shift or rotation of a constant by a constant amount.
static OpFoldResult foldShift(MLIRContext *context, Value input,
                              Attribute inputAttr, Attribute amountAttr,
                              Shift kind) {
  if (isIntConstant(amountAttr, 0))
    return input;
  std::optional<APInt> bits = bitsValue(inputAttr);
  std::optional<APInt> amount = intValue(amountAttr);
  if (!bits || !amount || !foldable(*bits))
    return {};
  std::optional<APInt> result = shift(kind, *bits, *amount);
  if (!result)
    return {};
  return getBits(context, *result);
}

OpFoldResult BitsShlOp::fold(FoldAdaptor adaptor) {
  return foldShift(getContext(), getInput(), adaptor.getInput(),
                   adaptor.getAmount(), Shift::Left);
}

OpFoldResult BitsLShrOp::fold(FoldAdaptor adaptor) {
  return foldShift(getContext(), getInput(), adaptor.getInput(),
                   adaptor.getAmount(), Shift::LogicalRight);
}

OpFoldResult BitsAShrOp::fold(FoldAdaptor adaptor) {
  return foldShift(getContext(), getInput(), adaptor.getInput(),
                   adaptor.getAmount(), Shift::ArithmeticRight);
}

OpFoldResult BitsRotrOp::fold(FoldAdaptor adaptor) {
  return foldShift(getContext(), getInput(), adaptor.getInput(),
                   adaptor.getAmount(), Shift::RotateRight);
}

OpFoldResult BitsRotlOp::fold(FoldAdaptor adaptor) {
  return foldShift(getContext(), getInput(), adaptor.getInput(),
                   adaptor.getAmount(), Shift::RotateLeft);
}

/// Folds a resize of a constant to a constant width.
template <typename Fn>
static OpFoldResult foldResize(MLIRContext *context, Attribute inputAttr,
                               Attribute widthAttr, Fn fn) {
  std::optional<APInt> bits = bitsValue(inputAttr);
  std::optional<APInt> width = intValue(widthAttr);
  if (!bits || !width || !foldable(*bits))
    return {};
  std::optional<APInt> result = fn(*bits, *width, maxFoldBits);
  if (!result)
    return {};
  return getBits(context, *result);
}

OpFoldResult BitsZExtOp::fold(FoldAdaptor adaptor) {
  return foldResize(getContext(), adaptor.getInput(), adaptor.getWidth(),
                    zeroExtend);
}

OpFoldResult BitsSExtOp::fold(FoldAdaptor adaptor) {
  return foldResize(getContext(), adaptor.getInput(), adaptor.getWidth(),
                    signExtend);
}

OpFoldResult BitsReplicateOp::fold(FoldAdaptor adaptor) {
  return foldResize(getContext(), adaptor.getInput(), adaptor.getWidth(),
                    replicate);
}

OpFoldResult BitsToUIntOp::fold(FoldAdaptor adaptor) {
  std::optional<APInt> a = bitsValue(adaptor.getOperand());
  if (!a || !foldable(*a))
    return {};
  return getInt(getContext(), toUInt(*a));
}

OpFoldResult BitsHighestSetBitOp::fold(FoldAdaptor adaptor) {
  std::optional<APInt> a = bitsValue(adaptor.getOperand());
  if (!a || !foldable(*a))
    return {};
  return getInt(getContext(), num::highestSetBit(*a));
}

OpFoldResult BitsLowestSetBitOp::fold(FoldAdaptor adaptor) {
  std::optional<APInt> a = bitsValue(adaptor.getOperand());
  if (!a || !foldable(*a))
    return {};
  return getInt(getContext(), num::lowestSetBit(*a));
}

OpFoldResult BitsCountOnesOp::fold(FoldAdaptor adaptor) {
  std::optional<APInt> a = bitsValue(adaptor.getOperand());
  if (!a || !foldable(*a))
    return {};
  return getInt(getContext(), num::countOnes(*a));
}

OpFoldResult BitsClmulOp::fold(FoldAdaptor adaptor) {
  std::optional<APInt> a = bitsValue(adaptor.getLhs());
  std::optional<APInt> b = bitsValue(adaptor.getRhs());
  if (!a || !b || a->getBitWidth() + b->getBitWidth() > maxFoldBits)
    return {};
  return getBits(getContext(), num::clmul(*a, *b));
}

OpFoldResult BitsToSIntOp::fold(FoldAdaptor adaptor) {
  std::optional<APInt> a = bitsValue(adaptor.getOperand());
  if (!a || !foldable(*a))
    return {};
  std::optional<APInt> result = toSInt(*a);
  if (!result)
    return {};
  return getInt(getContext(), *result);
}

OpFoldResult BitsAssumeWidthOp::fold(FoldAdaptor adaptor) {
  if (adaptor.getInput())
    return getInput();
  if (auto inner = getInput().getDefiningOp<BitsAssumeWidthOp>())
    if (inner.getWidth() == getWidth())
      return getInput();
  return {};
}

//===----------------------------------------------------------------------===//
// Real operations
//===----------------------------------------------------------------------===//

ParseResult RealConstantOp::parse(OpAsmParser &parser, OperationState &result) {
  APInt numerator, denominator;
  if (parseRational(parser, numerator, denominator) ||
      parser.parseOptionalAttrDict(result.attributes))
    return failure();
  result.addAttribute(
      "value", RealAttr::get(parser.getContext(), numerator, denominator));
  result.addTypes(RealType::get(parser.getContext()));
  return success();
}

void RealConstantOp::print(OpAsmPrinter &printer) {
  printer << " ";
  printRational(printer.getStream(), getValue());
  printer.printOptionalAttrDict((*this)->getAttrs(), {"value"});
}

OpFoldResult RealConstantOp::fold(FoldAdaptor) { return getValueAttr(); }

OpFoldResult RealAddOp::fold(FoldAdaptor adaptor) {
  return foldRealBinary(getContext(), adaptor.getLhs(), adaptor.getRhs(),
                        [](const Rational &a, const Rational &b) {
                          return std::optional<Rational>(add(a, b));
                        });
}

OpFoldResult RealSubOp::fold(FoldAdaptor adaptor) {
  return foldRealBinary(getContext(), adaptor.getLhs(), adaptor.getRhs(),
                        [](const Rational &a, const Rational &b) {
                          return std::optional<Rational>(sub(a, b));
                        });
}

OpFoldResult RealMulOp::fold(FoldAdaptor adaptor) {
  return foldRealBinary(getContext(), adaptor.getLhs(), adaptor.getRhs(),
                        [](const Rational &a, const Rational &b) {
                          return std::optional<Rational>(mul(a, b));
                        });
}

OpFoldResult RealNegOp::fold(FoldAdaptor adaptor) {
  if (auto inner = getOperand().getDefiningOp<RealNegOp>())
    return inner.getOperand();
  if (std::optional<Rational> a = realValue(adaptor.getOperand()))
    if (foldable(*a))
      return getReal(getContext(), neg(*a));
  return {};
}

OpFoldResult RealDivOp::fold(FoldAdaptor adaptor) {
  return foldRealBinary(
      getContext(), adaptor.getLhs(), adaptor.getRhs(),
      [](const Rational &a, const Rational &b) { return div(a, b); });
}

OpFoldResult RealPowOp::fold(FoldAdaptor adaptor) {
  std::optional<Rational> base = realValue(adaptor.getLhs());
  std::optional<APInt> exponent = intValue(adaptor.getRhs());
  if (!base || !exponent || !foldable(*base))
    return {};
  std::optional<Rational> result = pow(*base, *exponent, maxFoldBits);
  if (!result)
    return {};
  return getReal(getContext(), *result);
}

OpFoldResult RealCmpOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return getBool(getContext(), evaluate(getPredicate(), 0));
  std::optional<Rational> a = realValue(adaptor.getLhs());
  std::optional<Rational> b = realValue(adaptor.getRhs());
  if (!a || !b || !foldable(*a) || !foldable(*b))
    return {};
  return getBool(getContext(), evaluate(getPredicate(), compare(*a, *b)));
}

OpFoldResult RealFromIntOp::fold(FoldAdaptor adaptor) {
  if (std::optional<APInt> a = intValue(adaptor.getOperand()))
    if (foldable(*a))
      return getReal(getContext(), {*a, integer(1)});
  return {};
}

/// Folds a rounding of a rational to an integer.
static OpFoldResult foldRound(MLIRContext *context, Attribute operand,
                              APInt::Rounding rounding) {
  std::optional<Rational> a = realValue(operand);
  if (!a || !foldable(*a))
    return {};
  return getInt(context, round(*a, rounding));
}

OpFoldResult RealFloorOp::fold(FoldAdaptor adaptor) {
  return foldRound(getContext(), adaptor.getOperand(), APInt::Rounding::DOWN);
}

OpFoldResult RealCeilOp::fold(FoldAdaptor adaptor) {
  return foldRound(getContext(), adaptor.getOperand(), APInt::Rounding::UP);
}

OpFoldResult RealILog2Op::fold(FoldAdaptor adaptor) {
  std::optional<Rational> a = realValue(adaptor.getOperand());
  if (!a || !foldable(*a) || a->numerator.isZero())
    return {};
  return getInt(getContext(), ilog2(*a));
}

OpFoldResult RealTruncOp::fold(FoldAdaptor adaptor) {
  return foldRound(getContext(), adaptor.getOperand(),
                   APInt::Rounding::TOWARD_ZERO);
}

#define GET_OP_CLASSES
#include "isakit/Dialect/AP/APOps.cpp.inc"
