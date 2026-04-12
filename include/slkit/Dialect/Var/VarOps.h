#ifndef SLKIT_DIALECT_VAR_VAROPS_H
#define SLKIT_DIALECT_VAR_VAROPS_H

#include "slkit/Dialect/Var/VarDialect.h"
#include "slkit/Dialect/Var/VarTypes.h"
#include "mlir/IR/OpImplementation.h"
#include "mlir/IR/SymbolTable.h"
#include "mlir/Interfaces/ControlFlowInterfaces.h"
#include "mlir/Interfaces/MemorySlotInterfaces.h"
#include "mlir/Interfaces/SideEffectInterfaces.h"

#define GET_OP_CLASSES
#include "slkit/Dialect/Var/Var.h.inc"

#endif // SLKIT_DIALECT_VAR_VAROPS_H
