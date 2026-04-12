#ifndef SLKIT_CONVERSION_CONVERSIONPASSES_H
#define SLKIT_CONVERSION_CONVERSIONPASSES_H

#include "mlir/Pass/Pass.h"
#include "mlir/Pass/PassRegistry.h"

namespace slkit {

#define GEN_PASS_DECL
#include "slkit/Conversion/Passes.h.inc"

#define GEN_PASS_REGISTRATION
#include "slkit/Conversion/Passes.h.inc"

} // namespace slkit

#endif // SLKIT_CONVERSION_CONVERSIONPASSES_H
