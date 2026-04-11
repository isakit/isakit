#ifndef SLKIT_DIALECT_ASL_ASLOPS_H
#define SLKIT_DIALECT_ASL_ASLOPS_H

#include "slkit/Dialect/ASL/ASLAttributes.h"
#include "slkit/Dialect/ASL/ASLDialect.h"
#include "slkit/Dialect/ASL/ASLTypes.h"
#include "mlir/IR/BuiltinTypes.h"
#include "mlir/IR/OpImplementation.h"
#include "mlir/IR/SymbolTable.h"
#include "mlir/Interfaces/ControlFlowInterfaces.h"
#include "mlir/Interfaces/InferTypeOpInterface.h"
#include "mlir/Interfaces/SideEffectInterfaces.h"

#define GET_OP_CLASSES
#include "slkit/Dialect/ASL/ASL.h.inc"

#endif // SLKIT_DIALECT_ASL_ASLOPS_H
