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

/// Create a pass that lowers asl.int arithmetic and comparison ops to
/// arith dialect equivalents on i64. This enables MLIR's while-to-for
/// uplift and loop unrolling to work on the lowered ops.
std::unique_ptr<mlir::Pass> createLowerAslIntToArithPass();

/// Create a pass that uplifts scf.while loops using asl.le_int/asl.add_int
/// to scf.for loops with i64 induction variables.
std::unique_ptr<mlir::Pass> createUpliftWhileToForPass();

/// Create a pass that fully unrolls all scf.for loops with constant bounds.
std::unique_ptr<mlir::Pass> createUnrollLoopsPass();

} // namespace aslkit

#endif // ASLKIT_TRANSFORMS_PASSES_H
