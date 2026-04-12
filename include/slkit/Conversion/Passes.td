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

#endif // SLKIT_CONVERSION_PASSES_TD
