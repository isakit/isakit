#ifndef SLKIT_DIALECT_AP_APATTRIBUTES_H
#define SLKIT_DIALECT_AP_APATTRIBUTES_H

#include "mlir/IR/Attributes.h"
#include "mlir/IR/BuiltinAttributes.h"
#include "llvm/ADT/APInt.h"

#include "slkit/Dialect/AP/APEnums.h.inc"

#define GET_ATTRDEF_CLASSES
#include "slkit/Dialect/AP/APAttributes.h.inc"

namespace slkit {
namespace ap {

// Create a canonical RationalAttr: reduced by GCD, denominator positive,
// both APInts at minimum significant bits.
RationalAttr makeRationalAttr(mlir::MLIRContext *ctx, llvm::APInt num,
                              llvm::APInt den);

} // namespace ap
} // namespace slkit

#endif // SLKIT_DIALECT_AP_APATTRIBUTES_H
