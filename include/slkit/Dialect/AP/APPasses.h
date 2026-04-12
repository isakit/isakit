#ifndef SLKIT_DIALECT_AP_APPASSES_H
#define SLKIT_DIALECT_AP_APPASSES_H

#include "mlir/Pass/Pass.h"
#include "mlir/Pass/PassRegistry.h"

namespace slkit {
namespace ap {

#define GEN_PASS_DECL
#include "slkit/Dialect/AP/Passes.h.inc"

#define GEN_PASS_REGISTRATION
#include "slkit/Dialect/AP/Passes.h.inc"

} // namespace ap
} // namespace slkit

#endif // SLKIT_DIALECT_AP_APPASSES_H
