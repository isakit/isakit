#ifndef SLKIT_DIALECT_AP_PASSES_TD
#define SLKIT_DIALECT_AP_PASSES_TD

include "mlir/Pass/PassBase.td"

def APExpandConstraints : Pass<"ap-expand-constraints", "mlir::func::FuncOp"> {
  let summary = "Expand ap.constrain with small discrete value sets into scf.if chains";
  let description = [{
    When an ap.constrain has a small number of discrete values (e.g.,
    {4, 8} or [1, 3]), this pass expands it into a chain of comparisons
    and branches that yield an ap.constant for each possible value. This
    enables downstream constant folding and specialization for all consumers
    of the constrained value.
  }];
  let options = [
    Option<"maxValues", "max-values",
           "unsigned", /*default=*/"8",
           "Maximum number of discrete values to expand">
  ];
  let dependentDialects = [
    "slkit::ap::APDialect",
    "mlir::scf::SCFDialect"
  ];
}

def APMonomorphize : Pass<"ap-monomorphize", "mlir::ModuleOp"> {
  let summary = "Specialize functions for constant ap.int arguments";
  let description = [{
    Discovers call sites where !ap.int parameters have statically known values
    (ap.constant). Creates specialized clones with those parameters replaced by
    constants and removed from the function signature.

    The specialized clone is named by appending `$` and the constant values to
    the original function name (e.g., `@foo$32` for a call with ap.constant 32).

    The pass iterates until no new specializations are created, running
    canonicalization between rounds so that transitive call chains can
    specialize through intermediate functions.
  }];
  let options = [
    Option<"maxSpecializationsPerFunction", "max-specializations",
           "unsigned", /*default=*/"32",
           "Maximum number of specializations per function">
  ];
  let dependentDialects = [
    "slkit::ap::APDialect",
    "mlir::arith::ArithDialect",
    "mlir::func::FuncDialect"
  ];
}

def APLower : Pass<"ap-lower", "mlir::ModuleOp"> {
  let summary = "Lower constrained AP ops to fixed-width arith and comb ops";
  let description = [{
    Converts constrained `!ap.int` and `!ap.bits` values to fixed-width `iN`
    types, replacing AP dialect ops with `arith` and `comb` equivalents.

    This pass assumes `ap-propagate-constraints`, `ap-monomorphize`, and
    canonicalization have already run. Unconstrained values remain as
    `!ap.int`/`!ap.bits` for future bignum/dynamic lowering.
  }];
  let dependentDialects = [
    "slkit::ap::APDialect",
    "mlir::arith::ArithDialect",
    "mlir::func::FuncDialect",
    "circt::comb::CombDialect"
  ];
}

def APLowerConstraints : Pass<"ap-lower-constraints", "mlir::ModuleOp"> {
  let summary = "Lower ap.constrain and ap.bits.constrain ops to constrained types";
  let description = [{
    Reads `ap.constrain` and `ap.bits.constrain` ops with constant bounds and
    converts the constraint information into constrained type parameters
    (`!ap.int<...>` and `!ap.bits<N>`), erasing the constraint ops.

    After erasing constraint ops, the pass forward-propagates constrained types
    through ops with `SameOperandsAndResultType` so that result types stay
    consistent with operand types.

    Finally, function signatures and call sites are updated to reflect the new
    types.

    Dynamic constraints (non-constant bounds or widths) are left as-is.
  }];
  let dependentDialects = [
    "slkit::ap::APDialect",
    "mlir::func::FuncDialect"
  ];
}

def APPropagateConstraints : Pass<"ap-propagate-constraints", "mlir::func::FuncOp"> {
  let summary = "Propagate integer and bitvector constraints through arithmetic";
  let description = [{
    Propagates integer range constraints and bitvector width constraints through
    the dataflow graph. For AP integer ops with constrained inputs (via
    ap.constrain), inserts ap.constrain on the result with bounds computed using
    interval arithmetic. For AP bitvector ops with constrained inputs (via
    ap.bits.constrain), inserts ap.bits.constrain on the result with the width
    derived from the operation semantics.
  }];
  let dependentDialects = [
    "slkit::ap::APDialect",
    "mlir::arith::ArithDialect"
  ];
}

#endif // SLKIT_DIALECT_AP_PASSES_TD
