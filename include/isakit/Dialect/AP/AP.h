//===- AP.h - Arbitrary-precision values ------------------------*- C++ -*-===//
//
// The ap dialect holds integers of unbounded size, bitvectors whose width is
// a runtime value, and exact rationals.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_DIALECT_AP_AP_H
#define ISAKIT_DIALECT_AP_AP_H

#include "mlir/Bytecode/BytecodeOpInterface.h"
#include "mlir/Dialect/Arith/IR/Arith.h"
#include "mlir/IR/BuiltinAttributes.h"
#include "mlir/IR/Dialect.h"
#include "mlir/IR/OpDefinition.h"
#include "mlir/IR/OpImplementation.h"
#include "mlir/Interfaces/InferTypeOpInterface.h"
#include "mlir/Interfaces/SideEffectInterfaces.h"

#include "isakit/Dialect/AP/APDialect.h.inc"
#include "isakit/Dialect/AP/APEnums.h.inc"

#define GET_TYPEDEF_CLASSES
#include "isakit/Dialect/AP/APTypes.h.inc"

#define GET_ATTRDEF_CLASSES
#include "isakit/Dialect/AP/APAttributes.h.inc"

#define GET_OP_CLASSES
#include "isakit/Dialect/AP/APOps.h.inc"

#endif // ISAKIT_DIALECT_AP_AP_H
