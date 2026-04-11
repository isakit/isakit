#ifndef SLKIT_DIALECT_DYN_DYNOPS_H
#define SLKIT_DIALECT_DYN_DYNOPS_H

#include "slkit/Dialect/Dyn/DynAttributes.h"
#include "slkit/Dialect/Dyn/DynDialect.h"
#include "slkit/Dialect/Dyn/DynTypes.h"
#include "mlir/Bytecode/BytecodeOpInterface.h"
#include "mlir/IR/OpImplementation.h"
#include "mlir/Interfaces/SideEffectInterfaces.h"

#define GET_OP_CLASSES
#include "slkit/Dialect/Dyn/Dyn.h.inc"

#endif // SLKIT_DIALECT_DYN_DYNOPS_H
