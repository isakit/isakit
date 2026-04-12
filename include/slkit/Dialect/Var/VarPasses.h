#ifndef SLKIT_DIALECT_VAR_VARPASSES_H
#define SLKIT_DIALECT_VAR_VARPASSES_H

#include "mlir/Pass/Pass.h"
#include "mlir/Pass/PassRegistry.h"

namespace slkit {
namespace var {

#define GEN_PASS_DECL
#include "slkit/Dialect/Var/Passes.h.inc"

#define GEN_PASS_REGISTRATION
#include "slkit/Dialect/Var/Passes.h.inc"

} // namespace var
} // namespace slkit

#endif // SLKIT_DIALECT_VAR_VARPASSES_H
