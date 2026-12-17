//===- Var.h - Mutable storage ----------------------------------*- C++ -*-===//
//
// The var dialect holds mutable storage.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_DIALECT_VAR_VAR_H
#define ISAKIT_DIALECT_VAR_VAR_H

#include "mlir/Bytecode/BytecodeOpInterface.h"
#include "mlir/Dialect/UB/IR/UBOps.h"
#include "mlir/IR/Dialect.h"
#include "mlir/IR/OpDefinition.h"
#include "mlir/IR/SymbolTable.h"
#include "mlir/Interfaces/ControlFlowInterfaces.h"
#include "mlir/Interfaces/InferTypeOpInterface.h"
#include "mlir/Interfaces/MemorySlotInterfaces.h"
#include "mlir/Interfaces/SideEffectInterfaces.h"

#include "isakit/Dialect/Var/VarDialect.h.inc"
#include "isakit/Dialect/Var/VarEnums.h.inc"

#define GET_TYPEDEF_CLASSES
#include "isakit/Dialect/Var/VarTypes.h.inc"

#define GET_ATTRDEF_CLASSES
#include "isakit/Dialect/Var/VarAttributes.h.inc"

#define GET_OP_CLASSES
#include "isakit/Dialect/Var/VarOps.h.inc"

#endif // ISAKIT_DIALECT_VAR_VAR_H
