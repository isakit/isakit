//===- ISA.cpp - Specification language constructs ------------------------===//
//
// The inliner interface keeps isa.throw and isa.unreachable as terminators of
// inlined code, so that an exception raised by an inlined callee leaves the
// caller and a dynamic error stays an error. Calls through isa.invoke are not
// inlined.
//
//===----------------------------------------------------------------------===//

#include "isakit/Dialect/ISA/ISA.h"
#include "isakit/Dialect/Visibility.h"

#include "mlir/IR/Builders.h"
#include "mlir/IR/DialectImplementation.h"
#include "mlir/IR/Dominance.h"
#include "mlir/IR/Matchers.h"
#include "mlir/IR/PatternMatch.h"
#include "mlir/Interfaces/FunctionInterfaces.h"
#include "mlir/Transforms/InliningUtils.h"
#include "llvm/ADT/TypeSwitch.h"

using namespace mlir;
using namespace isakit::isa;
using isakit::parseVisibility;
using isakit::printVisibility;

#include "isakit/Dialect/ISA/ISADialect.cpp.inc"
#include "isakit/Dialect/ISA/ISAEnums.cpp.inc"

#define GET_TYPEDEF_CLASSES
#include "isakit/Dialect/ISA/ISATypes.cpp.inc"

#define GET_ATTRDEF_CLASSES
#include "isakit/Dialect/ISA/ISAAttributes.cpp.inc"

namespace {
struct ISAInlinerInterface : public DialectInlinerInterface {
  using DialectInlinerInterface::DialectInlinerInterface;

  bool isLegalToInline(Operation *call, Operation *, bool) const override {
    return !llvm::isa<InvokeOp>(call);
  }

  bool isLegalToInline(Region *, Region *, bool, IRMapping &) const override {
    return true;
  }

  /// Terminators of the dialect need a block of their own, so they are only
  /// inlined into function bodies, whose regions may hold several blocks.
  bool isLegalToInline(Operation *op, Region *dest, bool,
                       IRMapping &) const override {
    if (llvm::isa<ThrowOp, UnreachableOp>(op))
      return llvm::isa<FunctionOpInterface>(dest->getParentOp());
    return true;
  }

  /// Terminators of the dialect leave the function or end the program, so
  /// they remain in place.
  void handleTerminator(Operation *, Block *) const override {}

  bool allowSingleBlockOptimization(Block *block) const override {
    return !llvm::isa<ThrowOp, UnreachableOp>(block->getTerminator());
  }
};
} // namespace

void ISADialect::initialize() {
  addTypes<
#define GET_TYPEDEF_LIST
#include "isakit/Dialect/ISA/ISATypes.cpp.inc"
      >();
  addAttributes<
#define GET_ATTRDEF_LIST
#include "isakit/Dialect/ISA/ISAAttributes.cpp.inc"
      >();
  addOperations<
#define GET_OP_LIST
#include "isakit/Dialect/ISA/ISAOps.cpp.inc"
      >();
  addInterfaces<ISAInlinerInterface>();
}

static constexpr llvm::StringLiteral stageAttrName = "isa.stage";

LogicalResult ISADialect::verifyOperationAttribute(Operation *op,
                                                   NamedAttribute attr) {
  if (attr.getName() != stageAttrName)
    return success();
  if (!llvm::isa<ModuleOp>(op))
    return op->emitOpError("has 'isa.stage', which only a module may have");
  auto value = dyn_cast<StringAttr>(attr.getValue());
  if (!value || (value != "dynamic" && value != "static"))
    return op->emitOpError(
        "requires 'isa.stage' to be \"dynamic\" or \"static\"");
  return success();
}

Stage isakit::isa::getStage(ModuleOp module) {
  auto value = module->getAttrOfType<StringAttr>(stageAttrName);
  if (!value)
    return Stage::Unknown;
  if (value == "dynamic")
    return Stage::Dynamic;
  if (value == "static")
    return Stage::Static;
  return Stage::Unknown;
}

void isakit::isa::setStage(ModuleOp module, Stage stage) {
  if (stage == Stage::Unknown) {
    module->removeAttr(stageAttrName);
    return;
  }
  module->setAttr(stageAttrName,
                  StringAttr::get(module.getContext(), stage == Stage::Dynamic
                                                           ? "dynamic"
                                                           : "static"));
}

Operation *ISADialect::materializeConstant(OpBuilder &builder, Attribute value,
                                           Type type, Location loc) {
  if (auto attr = dyn_cast<StringAttr>(value)) {
    if (llvm::isa<StringType>(type))
      return StringConstantOp::create(builder, loc, attr);
    if (auto enumType = dyn_cast<EnumType>(type);
        enumType && enumType.getLabelIndex(attr.getValue()))
      return EnumConstantOp::create(builder, loc, enumType, attr);
  }
  if (auto attr = dyn_cast<isakit::ap::IntAttr>(value);
      attr && llvm::isa<isakit::ap::IntType>(type))
    return isakit::ap::IntConstantOp::create(builder, loc, attr);
  if (auto attr = dyn_cast<BoolAttr>(value); attr && type.isInteger(1))
    return arith::ConstantOp::create(builder, loc, attr);
  return nullptr;
}

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

LogicalResult EnumType::verify(function_ref<InFlightDiagnostic()> emitError,
                               StringAttr name, ArrayAttr labels) {
  if (labels.empty())
    return emitError() << "enumeration " << name << " has no labels";
  llvm::SmallDenseSet<StringRef> seen;
  for (Attribute label : labels) {
    auto string = dyn_cast<StringAttr>(label);
    if (!string)
      return emitError() << "enumeration labels must be strings";
    if (!seen.insert(string.getValue()).second)
      return emitError() << "enumeration " << name << " repeats the label "
                         << string;
  }
  return success();
}

std::optional<unsigned> EnumType::getLabelIndex(StringRef label) const {
  for (auto [index, attr] : llvm::enumerate(getLabels()))
    if (cast<StringAttr>(attr).getValue() == label)
      return index;
  return std::nullopt;
}

//===----------------------------------------------------------------------===//
// Errors
//===----------------------------------------------------------------------===//

LogicalResult AssertOp::canonicalize(AssertOp op, PatternRewriter &rewriter) {
  if (!matchPattern(op.getCondition(), m_One()))
    return failure();
  rewriter.eraseOp(op);
  return success();
}

/// Counts the shape operands of a type and the integers in it, or returns
/// false when a range count is missing, negative, or larger than `limit`.
static bool countShape(Type type, ArrayRef<int64_t> ranges, uint64_t limit,
                       uint64_t &operands, size_t &integers) {
  if (llvm::isa<isakit::ap::IntType>(type)) {
    if (integers >= ranges.size() || ranges[integers] < 0 ||
        uint64_t(ranges[integers]) > limit)
      return false;
    operands += 2 * ranges[integers++];
    return true;
  }
  if (llvm::isa<isakit::ap::BitsType>(type)) {
    ++operands;
    return true;
  }
  if (auto array = dyn_cast<ArrayType>(type)) {
    ++operands;
    return countShape(array.getElementType(), ranges, limit, operands,
                      integers);
  }
  if (auto structType = dyn_cast<circt::hw::StructType>(type))
    return llvm::all_of(structType.getElements(), [&](const auto &field) {
      return countShape(field.type, ranges, limit, operands, integers);
    });
  return true;
}

LogicalResult ArbitraryOp::verify() {
  ArrayRef<int64_t> ranges;
  if (getRanges())
    ranges = *getRanges();
  uint64_t operands = 0;
  size_t integers = 0;
  if (!countShape(getType(), ranges, getShape().size(), operands, integers) ||
      integers != ranges.size())
    return emitOpError("expects a range count for each integer in the type, "
                       "at most the number of shape operands");
  if (operands != getShape().size())
    return emitOpError("expects ")
           << operands << " shape operands, found " << getShape().size();
  return success();
}

namespace {
/// Rewrites the width of an unspecified bitvector into its shape operand.
struct WidthOfArbitrary : public OpRewritePattern<isakit::ap::BitsWidthOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(isakit::ap::BitsWidthOp op,
                                PatternRewriter &rewriter) const override {
    auto arbitrary = op.getOperand().getDefiningOp<ArbitraryOp>();
    if (!arbitrary)
      return failure();
    rewriter.replaceOp(op, arbitrary.getShape().front());
    return success();
  }
};
} // namespace

void ISADialect::getCanonicalizationPatterns(
    RewritePatternSet &patterns) const {
  patterns.add<WidthOfArbitrary>(getContext());
}

//===----------------------------------------------------------------------===//
// Strings
//===----------------------------------------------------------------------===//

OpFoldResult StringConstantOp::fold(FoldAdaptor) { return getValueAttr(); }

OpFoldResult StringConcatOp::fold(FoldAdaptor adaptor) {
  auto lhs = dyn_cast_if_present<StringAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_if_present<StringAttr>(adaptor.getRhs());
  if (!lhs || !rhs)
    return {};
  return StringAttr::get(getContext(), lhs.getValue() + rhs.getValue());
}

OpFoldResult StringEqOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), true);
  auto lhs = dyn_cast_if_present<StringAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_if_present<StringAttr>(adaptor.getRhs());
  if (!lhs || !rhs)
    return {};
  return BoolAttr::get(getContext(), lhs == rhs);
}

/// Returns whether values of a type have a printed form.
static bool isPrintable(Type type) {
  return llvm::isa<isakit::ap::IntType, isakit::ap::RealType,
                   isakit::ap::BitsType, EnumType, StringType>(type) ||
         type.isInteger(1);
}

LogicalResult PrintOp::verify() {
  for (Value arg : getArgs())
    if (!isPrintable(arg.getType()))
      return emitOpError("cannot print a value of type ") << arg.getType();
  return success();
}

LogicalResult ToStringOp::verify() {
  if (!isPrintable(getValue().getType()))
    return emitOpError("cannot print a value of type ") << getValue().getType();
  return success();
}

OpFoldResult ToStringOp::fold(FoldAdaptor adaptor) {
  if (llvm::isa<StringType>(getValue().getType()))
    return getValue();
  if (llvm::isa<EnumType>(getValue().getType()))
    if (auto label = dyn_cast_if_present<StringAttr>(adaptor.getValue()))
      return label;
  return {};
}

//===----------------------------------------------------------------------===//
// Bitvectors
//===----------------------------------------------------------------------===//

LogicalResult ClmulOp::verify() {
  if (getResult().getType().getIntOrFloatBitWidth() !=
      getLhs().getType().getIntOrFloatBitWidth() +
          getRhs().getType().getIntOrFloatBitWidth())
    return emitOpError("expects a result as wide as both operands together");
  return success();
}

//===----------------------------------------------------------------------===//
// Enumerations
//===----------------------------------------------------------------------===//

LogicalResult EnumConstantOp::verify() {
  if (!getType().getLabelIndex(getLabel()))
    return emitOpError("label ")
           << getLabelAttr() << " is not a label of " << getType();
  return success();
}

OpFoldResult EnumConstantOp::fold(FoldAdaptor) { return getLabelAttr(); }

OpFoldResult EnumEqOp::fold(FoldAdaptor adaptor) {
  if (getLhs() == getRhs())
    return BoolAttr::get(getContext(), true);
  auto lhs = dyn_cast_if_present<StringAttr>(adaptor.getLhs());
  auto rhs = dyn_cast_if_present<StringAttr>(adaptor.getRhs());
  if (!lhs || !rhs)
    return {};
  return BoolAttr::get(getContext(), lhs == rhs);
}

OpFoldResult EnumIndexOp::fold(FoldAdaptor adaptor) {
  auto label = dyn_cast_if_present<StringAttr>(adaptor.getValue());
  if (!label)
    return {};
  std::optional<unsigned> index =
      cast<EnumType>(getValue().getType()).getLabelIndex(label.getValue());
  if (!index)
    return {};
  return isakit::ap::IntAttr::get(getContext(), llvm::APInt(32, *index));
}

//===----------------------------------------------------------------------===//
// Arrays
//===----------------------------------------------------------------------===//

OpFoldResult ArrayLengthOp::fold(FoldAdaptor) {
  // A fill with a negative length gives an unspecified array, so only valid
  // lengths are forwarded.
  if (auto fill = getArray().getDefiningOp<ArrayFillOp>()) {
    Value length = fill.getLength();
    if (length.getDefiningOp<ArrayLengthOp>() ||
        length.getDefiningOp<isakit::ap::BitsWidthOp>())
      return length;
    isakit::ap::IntAttr attr;
    if (matchPattern(length, m_Constant(&attr)) &&
        !attr.getValue().isNegative())
      return attr;
  }
  if (auto assume = getArray().getDefiningOp<ArrayAssumeLengthOp>())
    return assume.getLength();
  if (auto arbitrary = getArray().getDefiningOp<ArbitraryOp>())
    return arbitrary.getShape().front();
  return {};
}

namespace {
/// Rewrites the length of an updated array into the length of the original.
struct LengthOfSet : public OpRewritePattern<ArrayLengthOp> {
  using OpRewritePattern::OpRewritePattern;

  LogicalResult matchAndRewrite(ArrayLengthOp op,
                                PatternRewriter &rewriter) const override {
    auto set = op.getArray().getDefiningOp<ArraySetOp>();
    if (!set)
      return failure();
    rewriter.replaceOpWithNewOp<ArrayLengthOp>(op, set.getArray());
    return success();
  }
};
} // namespace

void ArrayLengthOp::getCanonicalizationPatterns(RewritePatternSet &patterns,
                                                MLIRContext *context) {
  patterns.add<LengthOfSet>(context);
}

OpFoldResult ArrayGetOp::fold(FoldAdaptor) {
  if (auto fill = getArray().getDefiningOp<ArrayFillOp>())
    return fill.getValue();
  if (auto set = getArray().getDefiningOp<ArraySetOp>())
    if (set.getIndex() == getIndex())
      return set.getValue();
  return {};
}

//===----------------------------------------------------------------------===//
// Exceptions
//===----------------------------------------------------------------------===//

/// Looks up the exception type an operation refers to.
static FailureOr<ExceptionTypeOp>
lookupExceptionType(Operation *op, FlatSymbolRefAttr name,
                    SymbolTableCollection &symbolTable) {
  auto decl = symbolTable.lookupNearestSymbolFrom<ExceptionTypeOp>(op, name);
  if (!decl)
    return op->emitOpError("references an undefined exception type ") << name;
  return decl;
}

LogicalResult
ExceptionCreateOp::verifySymbolUses(SymbolTableCollection &symbolTable) {
  FailureOr<ExceptionTypeOp> decl =
      lookupExceptionType(*this, getExceptionTypeAttr(), symbolTable);
  if (failed(decl))
    return failure();
  if (decl->getPayload() != getPayload().getType())
    return emitOpError("has a payload of type ")
           << getPayload().getType() << " but the exception type expects "
           << decl->getPayload();
  return success();
}

LogicalResult
ExceptionIsOp::verifySymbolUses(SymbolTableCollection &symbolTable) {
  return lookupExceptionType(*this, getExceptionTypeAttr(), symbolTable);
}

OpFoldResult ExceptionIsOp::fold(FoldAdaptor) {
  if (auto create = getException().getDefiningOp<ExceptionCreateOp>())
    return BoolAttr::get(getContext(), create.getExceptionTypeAttr() ==
                                           getExceptionTypeAttr());
  return {};
}

LogicalResult
ExceptionPayloadOp::verifySymbolUses(SymbolTableCollection &symbolTable) {
  FailureOr<ExceptionTypeOp> decl =
      lookupExceptionType(*this, getExceptionTypeAttr(), symbolTable);
  if (failed(decl))
    return failure();
  if (decl->getPayload() != getType())
    return emitOpError("has type ")
           << getType() << " but the exception type has payload "
           << decl->getPayload();
  return success();
}

OpFoldResult ExceptionPayloadOp::fold(FoldAdaptor) {
  if (auto create = getException().getDefiningOp<ExceptionCreateOp>())
    if (create.getExceptionTypeAttr() == getExceptionTypeAttr())
      return create.getPayload();
  return {};
}

//===----------------------------------------------------------------------===//
// InvokeOp
//===----------------------------------------------------------------------===//

CallInterfaceCallable InvokeOp::getCallableForCallee() {
  return getCalleeAttr();
}

void InvokeOp::setCalleeFromCallable(CallInterfaceCallable callee) {
  setCalleeAttr(cast<FlatSymbolRefAttr>(cast<SymbolRefAttr>(callee)));
}

Operation::operand_range InvokeOp::getArgOperands() {
  return getCalleeOperands();
}

MutableOperandRange InvokeOp::getArgOperandsMutable() {
  return getCalleeOperandsMutable();
}

SuccessorOperands InvokeOp::getSuccessorOperands(unsigned index) {
  if (index == 0)
    return SuccessorOperands(getNormalDestOperandsMutable());
  return SuccessorOperands(1, getUnwindDestOperandsMutable());
}

LogicalResult InvokeOp::verify() {
  Block *unwind = getUnwindDest();
  if (unwind->getNumArguments() == 0 ||
      !llvm::isa<ExceptionType>(unwind->getArgument(0).getType()))
    return emitOpError("expects the first argument of the unwind successor to "
                       "have type !isa.exception");
  if (getResults().use_empty())
    return success();

  // The results are available where the edge to the normal successor
  // dominates. That holds in a block when the normal successor dominates it
  // and also dominates every other predecessor of the normal successor.
  Block *normal = getNormalDest();
  if (normal == unwind)
    return emitOpError("expects distinct normal and unwind successors when "
                       "the results are used");
  Block *self = (*this)->getBlock();
  Region *region = (*this)->getParentRegion();
  SmallVector<Block *> blocks;
  for (Operation *user : getResults().getUsers())
    blocks.push_back(region->findAncestorBlockInRegion(*user->getBlock()));
  if (normal->getSinglePredecessor() == self &&
      llvm::all_of(blocks, [&](Block *block) { return block == normal; }))
    return success();

  DominanceInfo dominance((*this)->getParentOp());
  for (Block *pred : normal->getPredecessors())
    if (pred != self && !dominance.dominates(normal, pred))
      return emitOpError("has results used although the normal successor has "
                         "a predecessor it does not dominate");
  for (Block *block : blocks)
    if (!block || !dominance.dominates(normal, block))
      return emitOpError("has results used where the normal successor does "
                         "not dominate");
  return success();
}

LogicalResult InvokeOp::verifySymbolUses(SymbolTableCollection &symbolTable) {
  auto callee = symbolTable.lookupNearestSymbolFrom<FunctionOpInterface>(
      *this, getCalleeAttr());
  if (!callee)
    return emitOpError("calls an undefined function ") << getCalleeAttr();
  auto type = dyn_cast<FunctionType>(callee.getFunctionType());
  if (!type || !llvm::equal(type.getInputs(), getCalleeOperands().getTypes()) ||
      !llvm::equal(type.getResults(), getResultTypes()))
    return emitOpError("does not match the type of ") << getCalleeAttr();
  return success();
}

#define GET_OP_CLASSES
#include "isakit/Dialect/ISA/ISAOps.cpp.inc"
