#ifndef SLKIT_CONVERSION_PASSES_TD
#define SLKIT_CONVERSION_PASSES_TD

include "mlir/Pass/PassBase.td"

def SCFToComb : Pass<"scf-to-comb", "mlir::func::FuncOp"> {
  let summary = "Lower scf.if to comb.mux";
  let description = [{
    Converts scf.if operations into comb.mux selections. Both branches are
    inlined (computed unconditionally) and the yielded results become comb.mux
    ops guarded by the original condition.

    This is designed for lowering pipelines where control flow must be converted
    to dataflow, such as SMT lowering. It assumes all operations in the scf.if
    regions are pure.
  }];
  let dependentDialects = [
    "circt::comb::CombDialect"
  ];
}

def APToArith : Pass<"ap-to-arith", "mlir::func::FuncOp"> {
  let summary = "Lower constrained AP integer ops to fixed-width arith ops";
  let description = [{
    For each AP integer value with a known constraint range (from ap.constrain),
    selects the narrowest iN that covers the range and replaces ap ops with
    arith equivalents. Unconstrained values are left as !ap.int for bigint
    lowering. The ap.constrain ops are erased.

    This is a dialect conversion pass: it uses MLIR's type conversion framework
    to systematically replace !ap.int with iN throughout the IR.
  }];
  let dependentDialects = [
    "mlir::arith::ArithDialect"
  ];
}

#endif // SLKIT_CONVERSION_PASSES_TD
