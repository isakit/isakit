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
                        mlir::Block *newDest) const final {
    // asl.unreachable is a terminator that stays as-is after inlining.
  }

  void handleTerminator(mlir::Operation *op,
                        mlir::ValueRange valuesToRepl) const final {
    // asl.unreachable produces no values; nothing to replace.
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
  if (auto bitsType = mlir::dyn_cast<BitsType>(type)) {
    if (auto intAttr = mlir::dyn_cast<mlir::IntegerAttr>(value))
      return BitsConstantOp::create(builder, loc, bitsType, intAttr);
  }
  if (mlir::isa<RealType>(type)) {
    if (auto ratAttr = mlir::dyn_cast<RationalAttr>(value))
      return RealConstantOp::create(builder, loc, ratAttr);
  }
  if (mlir::isa<StringType>(type)) {
    if (auto strAttr = mlir::dyn_cast<mlir::StringAttr>(value))
      return StringConstantOp::create(builder, loc, strAttr);
  }
  // i1 results from comparison folds.
  if (type.isInteger(1)) {
    if (auto intAttr = mlir::dyn_cast<mlir::IntegerAttr>(value))
      return mlir::arith::ConstantOp::create(builder, loc, intAttr);
  }
  return nullptr;
}
