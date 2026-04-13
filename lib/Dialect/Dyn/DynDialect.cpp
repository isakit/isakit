#include "slkit/Dialect/Dyn/DynDialect.h"
#include "slkit/Dialect/Dyn/DynAttributes.h"
#include "slkit/Dialect/Dyn/DynOps.h"
#include "slkit/Dialect/Dyn/DynTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/DialectImplementation.h"
#include "mlir/Transforms/InliningUtils.h"
#include "llvm/ADT/TypeSwitch.h"

using namespace mlir;
using namespace slkit;
using namespace slkit::dyn;

#include "slkit/Dialect/Dyn/DynEnums.cpp.inc"

#define GET_ATTRDEF_CLASSES
#include "slkit/Dialect/Dyn/DynAttributes.cpp.inc"

#define GET_TYPEDEF_CLASSES
#include "slkit/Dialect/Dyn/DynTypes.cpp.inc"

Operation *DynDialect::materializeConstant(OpBuilder &builder, Attribute value,
                                           Type type, Location loc) {
  if (auto intAttr = dyn_cast<IntegerAttr>(value)) {
    if (isa<BitsType>(type))
      return ConstantOp::create(builder, loc, type, intAttr);
    // Handle builtin integer types (e.g., i1 from icmp).
    if (isa<IntegerType>(type))
      return arith::ConstantOp::create(builder, loc, intAttr);
  }
  return nullptr;
}

namespace {
struct DynInlinerInterface : public DialectInlinerInterface {
  using DialectInlinerInterface::DialectInlinerInterface;
  bool isLegalToInline(Operation *, Region *, bool, IRMapping &) const override {
    return true;
  }
  bool isLegalToInline(Region *, Region *, bool, IRMapping &) const override {
    return true;
  }
};
} // namespace

void DynDialect::initialize() {
  addOperations<
#define GET_OP_LIST
#include "slkit/Dialect/Dyn/Dyn.cpp.inc"
      >();
  addTypes<
#define GET_TYPEDEF_LIST
#include "slkit/Dialect/Dyn/DynTypes.cpp.inc"
      >();
  addAttributes<
#define GET_ATTRDEF_LIST
#include "slkit/Dialect/Dyn/DynAttributes.cpp.inc"
      >();
  addInterfaces<DynInlinerInterface>();
}

#include "slkit/Dialect/Dyn/DynDialect.cpp.inc"
