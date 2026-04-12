#ifndef SLKIT_DIALECT_AP_APUTILS_H
#define SLKIT_DIALECT_AP_APUTILS_H

#include "slkit/Dialect/AP/APOps.h"
#include "llvm/ADT/SmallVector.h"
#include <optional>

namespace slkit {
namespace ap {

// Try to extract a constant int64_t from an ap.constant op.
std::optional<int64_t> getConstantInt(mlir::Value v);

// Try to extract a static bounding range [lo, hi] from an ap.constrain op.
// Returns false if any bound is non-constant.
bool getStaticBounds(ConstrainOp constrainOp, int64_t &lo, int64_t &hi);

// Compute the minimum signed bit width needed to represent [lo, hi].
unsigned getMinWidth(int64_t lo, int64_t hi);

// Enumerate the discrete values from an ap.constrain op. Returns false if
// the total count exceeds maxValues or if any bound is non-constant.
bool enumerateConstrainValues(ConstrainOp constrainOp, unsigned maxValues,
                               llvm::SmallVectorImpl<int64_t> &values);

} // namespace ap
} // namespace slkit

#endif // SLKIT_DIALECT_AP_APUTILS_H
