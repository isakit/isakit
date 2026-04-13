#ifndef SLKIT_DIALECT_AP_PASSES_TD
#define SLKIT_DIALECT_AP_PASSES_TD

include "mlir/Pass/PassBase.td"

def APExpandToIndex : Pass<"ap-expand-to-index", "mlir::func::FuncOp"> {
  let summary = "Expand ap.to_index on small constraint sets into scf.if chains";
  let description = [{
    When an ap.to_index converts a constrained !ap.int with a small number of
    discrete values (e.g., !ap.int<4, 8> or !ap.int<32, 64>), this pass expands
    it into a chain of comparisons and branches that yield a constant index for
    each possible value. This enables downstream passes (like dyn-monomorphize)
    to specialize code for each concrete width.
  }];
  let options = [
    Option<"maxValues", "max-values",
           "unsigned", /*default=*/"8",
           "Maximum number of discrete values to expand">
  ];
  let dependentDialects = [
    "slkit::ap::APDialect",
    "mlir::arith::ArithDialect",
    "mlir::scf::SCFDialect"
  ];
}

def APExpandConstraints : Pass<"ap-expand-constraints", "mlir::func::FuncOp"> {
  let summary = "Expand ap.constrain with small discrete value sets into scf.if chains";
  let description = [{
    When an ap.constrain has a small number of discrete values (e.g.,
    {4, 8} or [1, 3]), this pass expands it into a chain of comparisons
    and branches that yield an ap.constant for each possible value. This
    enables downstream constant folding and specialization for all consumers
    of the constrained value, not just ap.to_index.

    This subsumes ap-expand-to-index: after this pass, any ap.to_index
    consuming the result will see ap.constant values that fold to
    arith.constant indices via canonicalization.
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

def APPropagateConstraints : Pass<"ap-propagate-constraints", "mlir::func::FuncOp"> {
  let summary = "Propagate integer constraints through arithmetic";
  let description = [{
    For each AP integer arithmetic op whose inputs have constraints (via
    ap.constrain), inserts an ap.constrain on the result with bounds computed
    from the input bounds using interval arithmetic. The bound computations
    are expressed as AP ops so that canonicalize folds them to constants.
  }];
  let dependentDialects = [
    "slkit::ap::APDialect"
  ];
}

#endif // SLKIT_DIALECT_AP_PASSES_TD
