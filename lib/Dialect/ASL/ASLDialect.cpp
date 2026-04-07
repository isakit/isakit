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
  using mlir::DialectInlinerInterface::DialectInlinerInterface;

  bool isLegalToInline(mlir::Operation *call, mlir::Operation *callable,
                       bool wouldBeCloned) const final {
    // Don't inline functions with early returns (multiple asl.return ops).
    // The inliner can't handle return ops nested inside structured control
    // flow regions.
    if (auto funcOp = mlir::dyn_cast<FuncOp>(callable)) {
      if (auto *region = funcOp.getCallableRegion()) {
        unsigned returnCount = 0;
        region->walk([&](ReturnOp) { ++returnCount; });
        if (returnCount > 1)
          return false;
      }
    }
    return true;
  }

  bool isLegalToInline(mlir::Operation *, mlir::Region *, bool,
                       mlir::IRMapping &) const final {
    return true;
  }

  bool isLegalToInline(mlir::Region *, mlir::Region *, bool,
                       mlir::IRMapping &) const final {
    return true;
  }

  void handleTerminator(mlir::Operation *op,
                        mlir::ValueRange valuesToRepl) const final {
    // Only handle asl.return; other terminators (asl.yield) are left as-is.
    auto returnOp = mlir::dyn_cast<ReturnOp>(op);
    if (!returnOp)
      return;
    for (const auto &it : llvm::enumerate(returnOp.getOperands()))
      valuesToRepl[it.index()].replaceAllUsesWith(it.value());
  }
};
} // namespace

//===----------------------------------------------------------------------===//
// Dialect specification.
//===----------------------------------------------------------------------===//

// Pull in the dialect definition.
#include "aslkit/Dialect/ASL/ASLDialect.cpp.inc"

void ASLDialect::initialize() {
  // Register types.
  registerTypes();

  // Register attributes.
  registerAttributes();

  // Register operations.
  addOperations<
#define GET_OP_LIST
#include "aslkit/Dialect/ASL/ASL.cpp.inc"
      >();

  addInterfaces<ASLInlinerInterface>();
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
