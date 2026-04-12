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

def VarToEmitC : Pass<"var-to-emitc", "mlir::ModuleOp"> {
  let summary = "Lower var dialect ops to emitc dialect ops";
  let description = [{
    Converts var.global, var.global.read, var.global.write, and var.yield ops
    to their emitc equivalents (emitc.global, emitc.get_global, emitc.load,
    emitc.assign). Also lowers var.local, var.local.read, and var.local.write
    to emitc.variable, emitc.load, and emitc.assign.

    var.field_ref and var.array_ref must be eliminated (e.g. by SROA) before
    running this pass.
  }];
  let dependentDialects = [
    "mlir::emitc::EmitCDialect"
  ];
}

def VarToLLVM : Pass<"var-to-llvm", "mlir::ModuleOp"> {
  let summary = "Lower var dialect ops to LLVM dialect ops";
  let description = [{
    Converts var.global, var.global.read, var.global.write, and var.yield ops
    to their LLVM equivalents (llvm.mlir.global, llvm.mlir.addressof, llvm.load,
    llvm.store). Also lowers var.local, var.local.read, and var.local.write
    to llvm.alloca, llvm.load, and llvm.store.

    var.field_ref and var.array_ref must be eliminated (e.g. by SROA) before
    running this pass.
  }];
  let dependentDialects = [
    "mlir::LLVM::LLVMDialect"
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

def HWToEmitC : Pass<"hw-to-emitc", "mlir::ModuleOp"> {
  let summary = "Lower HW aggregate ops to emitc dialect ops";
  let description = [{
    Converts hw.struct and hw.array operations to their emitc equivalents.
    Struct types are lowered to emitc.opaque types backed by C struct typedefs,
    and array types are lowered to emitc.opaque types backed by C struct-wrapped
    arrays (for value semantics). Type declarations are emitted as
    emitc.verbatim ops at the module level.

    Supported ops: hw.struct_create, hw.struct_extract, hw.struct_inject,
    hw.struct_explode, hw.array_create, hw.array_get, hw.array_inject,
    hw.aggregate_constant.
  }];
  let dependentDialects = [
    "mlir::emitc::EmitCDialect",
    "mlir::arith::ArithDialect"
  ];
}

def APToSMT : Pass<"ap-to-smt", "mlir::func::FuncOp"> {
  let summary = "Lower AP integer ops to SMT bitvector and integer ops";
  let description = [{
    For each AP integer value with a known constraint range (from ap.constrain),
    selects the narrowest !smt.bv<N> that covers the range and replaces ap ops
    with SMT bitvector equivalents. Unconstrained AP integers are lowered to
    !smt.int with SMT integer theory operations. The ap.constrain ops are erased.

    Operations on !ap.real are not supported and will cause a lowering error.
  }];
  let dependentDialects = [
    "mlir::smt::SMTDialect"
  ];
}

def ECFToCF : Pass<"ecf-to-cf", "mlir::ModuleOp"> {
  let summary = "Lower ECF exception ops to CF guards and Var globals";
  let description = [{
    Eliminates ecf.try, ecf.throw, and ecf.yield by making exception state
    explicit, following the same approach as Sail's C code generator.

    Exception state is materialized as var.global ops: a boolean flag
    (__ecf_have_exception), an integer tag (__ecf_exception_tag), and one
    payload global per exception type. Throws write the globals and branch to
    a dispatch block. Guards (cf.cond_br) are inserted after calls to
    may-throw functions to check the exception flag. Try bodies are inlined
    with dispatch logic that checks the tag and branches to the matching
    handler.

    A throwing-effect analysis computes the transitive set of functions that
    may throw, so guards are only inserted after calls that could actually
    raise an exception.
  }];
  let dependentDialects = [
    "slkit::var::VarDialect",
    "mlir::cf::ControlFlowDialect",
    "mlir::arith::ArithDialect",
    "mlir::ub::UBDialect"
  ];
}

#endif // SLKIT_CONVERSION_PASSES_TD
