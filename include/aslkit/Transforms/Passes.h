//===- Passes.h - ASLKit transform passes -----------------------*- C++ -*-===//
//
// This file declares ASLKit-specific transform passes.
//
//===----------------------------------------------------------------------===//

#ifndef ASLKIT_TRANSFORMS_PASSES_H
#define ASLKIT_TRANSFORMS_PASSES_H

#include "mlir/Pass/Pass.h"

namespace aslkit {

/// Create a pass that aggressively inlines all function calls. Unlike MLIR's
/// built-in inliner, this pass walks all nested regions to find calls, and
/// errors if any call cannot be inlined. External declarations (functions
/// without bodies) are left as-is.
std::unique_ptr<mlir::Pass> createFullyInlinePass();

} // namespace aslkit

#endif // ASLKIT_TRANSFORMS_PASSES_H
