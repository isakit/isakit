#include "slkit/Dialect/AP/APDialect.h"
#include "slkit/Dialect/AP/APAttributes.h"
#include "slkit/Dialect/AP/APOps.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/IR/Builders.h"
#include "mlir/IR/DialectImplementation.h"
#include "llvm/ADT/TypeSwitch.h"

using namespace mlir;
using namespace slkit;
using namespace slkit::ap;

#include "slkit/Dialect/AP/APEnums.cpp.inc"

#define GET_ATTRDEF_CLASSES
#include "slkit/Dialect/AP/APAttributes.cpp.inc"

#define GET_TYPEDEF_CLASSES
#include "slkit/Dialect/AP/APTypes.cpp.inc"

Operation *APDialect::materializeConstant(OpBuilder &builder, Attribute value,
                                           Type type, Location loc) {
  if (auto intAttr = dyn_cast<IntegerAttr>(value)) {
    if (isa<IntType>(type))
      return ConstantOp::create(builder, loc, type, intAttr);
    // Handle builtin integer types (e.g., i1 from cmpi).
    if (isa<IntegerType>(type))
      return arith::ConstantOp::create(builder, loc, intAttr);
  }
  return nullptr;
}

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
}

#include "slkit/Dialect/AP/APDialect.cpp.inc"
