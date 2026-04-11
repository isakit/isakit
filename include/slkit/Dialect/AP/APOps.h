#ifndef SLKIT_DIALECT_AP_APOPS_H
#define SLKIT_DIALECT_AP_APOPS_H

#include "slkit/Dialect/AP/APAttributes.h"
#include "slkit/Dialect/AP/APDialect.h"
#include "slkit/Dialect/AP/APTypes.h"
#include "mlir/Bytecode/BytecodeOpInterface.h"
#include "mlir/IR/OpImplementation.h"
#include "mlir/Interfaces/SideEffectInterfaces.h"

#define GET_OP_CLASSES
#include "slkit/Dialect/AP/AP.h.inc"

#endif // SLKIT_DIALECT_AP_APOPS_H
