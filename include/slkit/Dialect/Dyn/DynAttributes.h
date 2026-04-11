#ifndef SLKIT_DIALECT_DYN_DYNATTRIBUTES_H
#define SLKIT_DIALECT_DYN_DYNATTRIBUTES_H

#include "mlir/IR/Attributes.h"
#include "mlir/IR/BuiltinAttributes.h"

#include "slkit/Dialect/Dyn/DynEnums.h.inc"

#define GET_ATTRDEF_CLASSES
#include "slkit/Dialect/Dyn/DynAttributes.h.inc"

#endif // SLKIT_DIALECT_DYN_DYNATTRIBUTES_H
