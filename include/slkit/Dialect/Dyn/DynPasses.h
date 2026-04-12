#ifndef SLKIT_DIALECT_DYN_DYNPASSES_H
#define SLKIT_DIALECT_DYN_DYNPASSES_H

#include "mlir/Pass/Pass.h"
#include "mlir/Pass/PassRegistry.h"

namespace slkit {
namespace dyn {

#define GEN_PASS_DECL
#include "slkit/Dialect/Dyn/Passes.h.inc"

#define GEN_PASS_REGISTRATION
#include "slkit/Dialect/Dyn/Passes.h.inc"

} // namespace dyn
} // namespace slkit

#endif // SLKIT_DIALECT_DYN_DYNPASSES_H
