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

#endif // SLKIT_DIALECT_AP_PASSES_TD
