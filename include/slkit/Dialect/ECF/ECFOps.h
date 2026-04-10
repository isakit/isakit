#ifndef SLKIT_DIALECT_ECF_ECFOPS_H
#define SLKIT_DIALECT_ECF_ECFOPS_H

#include "slkit/Dialect/ECF/ECFDialect.h"
#include "mlir/IR/OpImplementation.h"
#include "mlir/Interfaces/ControlFlowInterfaces.h"
#include "mlir/Interfaces/SideEffectInterfaces.h"

#define GET_OP_CLASSES
#include "slkit/Dialect/ECF/ECF.h.inc"

#endif // SLKIT_DIALECT_ECF_ECFOPS_H
