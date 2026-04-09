//===- ASLDialect.cpp - ASL dialect implementation ------------------------===//
//
// This file implements the ASL dialect.
//
//===----------------------------------------------------------------------===//

#include "aslkit/Dialect/ASL/ASLAttributes.h"
#include "aslkit/Dialect/ASL/ASLDialect.h"
#include "aslkit/Dialect/ASL/ASLOps.h"
#include "aslkit/Dialect/ASL/ASLTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/PatternMatch.h"
#include "mlir/Transforms/InliningUtils.h"

using namespace aslkit::asl;

//===----------------------------------------------------------------------===//
// Inliner interface
//===----------------------------------------------------------------------===//

namespace {
struct ASLInlinerInterface : public mlir::DialectInlinerInterface {
  using DialectInlinerInterface::DialectInlinerInterface;

  bool isLegalToInline(mlir::Operation *, mlir::Region *, bool,
                       mlir::IRMapping &) const final {
    return true;
  }

  bool isLegalToInline(mlir::Region *, mlir::Region *, bool,
                       mlir::IRMapping &) const final {
    return true;
  }

  void handleTerminator(mlir::Operation *op,
                        mlir::Block *newDest) const final {}

  void handleTerminator(mlir::Operation *op,
                        mlir::ValueRange valuesToRepl) const final {}
};

/// Fold unrealized_conversion_cast(arith.constant : iN) → asl.const.int
/// when the result type is !asl.int and the value fits in 64 bits.
struct FoldArithConstCastToAslInt
    : public mlir::OpRewritePattern<mlir::UnrealizedConversionCastOp> {
  using OpRewritePattern::OpRewritePattern;

  mlir::LogicalResult
  matchAndRewrite(mlir::UnrealizedConversionCastOp op,
                  mlir::PatternRewriter &rewriter) const override {
    if (op.getNumOperands() != 1 || op.getNumResults() != 1)
      return mlir::failure();
    if (!mlir::isa<IntType>(op.getResult(0).getType()))
      return mlir::failure();
    mlir::Operation *srcOp = op.getOperands()[0].getDefiningOp();
    if (!srcOp || srcOp->getName().getStringRef() != "arith.constant")
      return mlir::failure();
    auto intAttr =
        mlir::dyn_cast_or_null<mlir::IntegerAttr>(srcOp->getAttr("value"));
    if (!intAttr || !intAttr.getValue().isSignedIntN(64))
      return mlir::failure();
    mlir::APInt apVal = intAttr.getValue();
    unsigned width = std::max(apVal.getBitWidth(), 64u);
    if (width > apVal.getBitWidth())
      apVal = apVal.zext(width);
    auto attr = mlir::IntegerAttr::get(
        mlir::IntegerType::get(op.getContext(), width), apVal);
    rewriter.replaceOpWithNewOp<IntConstantOp>(op, attr);
    return mlir::success();
  }
};

} // namespace

//===----------------------------------------------------------------------===//
// Dialect specification.
//===----------------------------------------------------------------------===//

// Pull in the dialect definition.
#include "aslkit/Dialect/ASL/ASLDialect.cpp.inc"

void ASLDialect::initialize() {
  addInterfaces<ASLInlinerInterface>();

  // Register types.
  registerTypes();

  // Register attributes.
  registerAttributes();

  // Register operations.
  addOperations<
#define GET_OP_LIST
#include "aslkit/Dialect/ASL/ASL.cpp.inc"
      >();
}

//===----------------------------------------------------------------------===//
// Dialect canonicalization
//===----------------------------------------------------------------------===//

void ASLDialect::getCanonicalizationPatterns(
    mlir::RewritePatternSet &results) const {
  results.add<FoldArithConstCastToAslInt>(getContext());
}

//===----------------------------------------------------------------------===//
// Constant materialization
//===----------------------------------------------------------------------===//

mlir::Operation *ASLDialect::materializeConstant(mlir::OpBuilder &builder,
                                                 mlir::Attribute value,
                                                 mlir::Type type,
                                                 mlir::Location loc) {
  if (mlir::isa<IntType>(type)) {
    if (auto intAttr = mlir::dyn_cast<mlir::IntegerAttr>(value))
      return IntConstantOp::create(builder, loc, intAttr);
  }
  if (auto integerType = mlir::dyn_cast<mlir::IntegerType>(type)) {
    if (integerType.getWidth() > 1) {
      if (auto intAttr = mlir::dyn_cast<mlir::IntegerAttr>(value))
        return mlir::arith::ConstantOp::create(builder, loc, intAttr);
    }
  }
  if (mlir::isa<RealType>(type)) {
    if (auto ratAttr = mlir::dyn_cast<RationalAttr>(value))
      return RealConstantOp::create(builder, loc, ratAttr);
  }
  if (mlir::isa<StringType>(type)) {
    if (auto strAttr = mlir::dyn_cast<mlir::StringAttr>(value))
      return StringConstantOp::create(builder, loc, strAttr);
  }
  if (mlir::isa<EnumType>(type)) {
    if (auto strAttr = mlir::dyn_cast<mlir::StringAttr>(value))
      return EnumConstantOp::create(builder, loc, type, strAttr);
  }
  // i1 results from comparison folds.
  if (type.isInteger(1)) {
    if (auto intAttr = mlir::dyn_cast<mlir::IntegerAttr>(value))
      return mlir::arith::ConstantOp::create(builder, loc, intAttr);
  }
  return nullptr;
}
