#ifndef SLKIT_DIALECT_DYN_PASSES_TD
#define SLKIT_DIALECT_DYN_PASSES_TD

include "mlir/Pass/PassBase.td"

def DynMonomorphize : Pass<"dyn-monomorphize", "mlir::ModuleOp"> {
  let summary = "Specialize functions for concrete bitvector widths";
  let description = [{
    Discovers call sites where index or !ap.int parameters have statically
    known values (arith.constant, ap.constant) or where !dyn.bits arguments
    originate from dyn.from_static (known iN width). Creates specialized
    clones with those parameters replaced by constants and the function
    signature updated to use concrete types.

    Also handles intra-function width-dependent branches: when an scf.if
    yields a constant index per branch, subsequent code is duplicated into
    each branch so that each copy sees a constant width.
  }];
  let options = [
    Option<"maxSpecializationsPerFunction", "max-specializations",
           "unsigned", /*default=*/"32",
           "Maximum number of specializations per function">
  ];
  let dependentDialects = [
    "slkit::dyn::DynDialect",
    "slkit::ap::APDialect",
    "mlir::arith::ArithDialect",
    "mlir::func::FuncDialect",
    "mlir::scf::SCFDialect"
  ];
}

def DynToComb : Pass<"dyn-to-comb", "mlir::ModuleOp"> {
  let summary = "Lower statically-resolvable dyn ops to comb";
  let description = [{
    Convert `dyn` dialect operations to `comb` dialect equivalents when the
    bitvector width can be statically resolved. Values originating from
    `dyn.from_static`, `dyn.constant`, or width-constant `dyn.zeros`/`dyn.ones`
    are traced through the dataflow graph; any downstream `dyn` op whose
    `!dyn.bits` operands are all statically resolved is replaced by the
    corresponding `comb` op on `iN` types.

    Operations that cannot be resolved (e.g., truly dynamic widths or
    `!ap.int` conversions) are left unchanged.
  }];
  let dependentDialects = [
    "circt::comb::CombDialect",
    "mlir::arith::ArithDialect"
  ];
}

#endif // SLKIT_DIALECT_DYN_PASSES_TD
