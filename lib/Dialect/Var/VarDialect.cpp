#include "slkit/Dialect/Var/VarDialect.h"
#include "slkit/Dialect/Var/VarOps.h"
#include "slkit/Dialect/Var/VarTypes.h"
#include "mlir/IR/DialectImplementation.h"
#include "llvm/ADT/TypeSwitch.h"

using namespace slkit;
using namespace slkit::var;

#define GET_TYPEDEF_CLASSES
#include "slkit/Dialect/Var/VarTypes.cpp.inc"

void VarDialect::initialize() {
  addOperations<
#define GET_OP_LIST
#include "slkit/Dialect/Var/Var.cpp.inc"
      >();
  addTypes<
#define GET_TYPEDEF_LIST
#include "slkit/Dialect/Var/VarTypes.cpp.inc"
      >();
}

#include "slkit/Dialect/Var/VarDialect.cpp.inc"
