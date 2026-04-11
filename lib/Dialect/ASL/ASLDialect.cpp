#include "slkit/Dialect/ASL/ASLDialect.h"
#include "slkit/Dialect/ASL/ASLAttributes.h"
#include "slkit/Dialect/ASL/ASLOps.h"
#include "slkit/Dialect/ASL/ASLTypes.h"
#include "mlir/IR/DialectImplementation.h"
#include "llvm/ADT/TypeSwitch.h"

using namespace slkit;
using namespace slkit::asl;

#include "slkit/Dialect/ASL/ASLEnums.cpp.inc"

#define GET_ATTRDEF_CLASSES
#include "slkit/Dialect/ASL/ASLAttributes.cpp.inc"

#define GET_TYPEDEF_CLASSES
#include "slkit/Dialect/ASL/ASLTypes.cpp.inc"

void ASLDialect::initialize() {
  addOperations<
#define GET_OP_LIST
#include "slkit/Dialect/ASL/ASL.cpp.inc"
      >();
  addTypes<
#define GET_TYPEDEF_LIST
#include "slkit/Dialect/ASL/ASLTypes.cpp.inc"
      >();
  addAttributes<
#define GET_ATTRDEF_LIST
#include "slkit/Dialect/ASL/ASLAttributes.cpp.inc"
      >();
}

mlir::Operation *ASLDialect::materializeConstant(mlir::OpBuilder &builder,
                                                 mlir::Attribute value,
                                                 mlir::Type type,
                                                 mlir::Location loc) {
  return nullptr;
}

#include "slkit/Dialect/ASL/ASLDialect.cpp.inc"
