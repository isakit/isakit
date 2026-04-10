#include "slkit/Dialect/ECF/ECFDialect.h"
#include "slkit/Dialect/ECF/ECFOps.h"

using namespace slkit;
using namespace slkit::ecf;

void ECFDialect::initialize() {
  addOperations<
#define GET_OP_LIST
#include "slkit/Dialect/ECF/ECF.cpp.inc"
      >();
}

#include "slkit/Dialect/ECF/ECFDialect.cpp.inc"
