#ifndef SLKIT_DIALECT_VAR_PASSES_TD
#define SLKIT_DIALECT_VAR_PASSES_TD

include "mlir/Pass/PassBase.td"

def VarGlobalDSE : Pass<"var-global-dse", "mlir::ModuleOp"> {
  let summary = "Eliminate dead stores to private globals";
  let description = [{
    Remove private globals that are never read. Any `var.global.write` ops
    referencing such globals are also removed.
  }];
}

def VarGlobalToLocal : Pass<"var-global-to-local", "mlir::ModuleOp"> {
  let summary = "Convert globals to locals threaded through functions";
  let description = [{
    Replaces private `var.global` declarations with `var.local` variables by
    threading global state through function arguments and return values.

    For each private global, every function that transitively accesses it
    (directly or via calls) gets an extra argument (incoming value) and return
    value (outgoing value). Within each function, a `var.local` is created from
    the argument, `var.global.read`/`var.global.write` ops are replaced with
    `var.local.read`/`var.local.write`, and the local is read before each
    return. Call sites are updated to pass and receive the threaded values.

    This is designed for lowering pipelines where global mutable state must
    be eliminated, such as SMT lowering.
  }];
  let dependentDialects = [
    "slkit::var::VarDialect",
    "mlir::func::FuncDialect"
  ];
}

def VarGlobalSROA : Pass<"var-global-sroa", "mlir::ModuleOp"> {
  let summary = "Decompose private globals of aggregate type";
  let description = [{
    Replace private globals of `!hw.struct` type with one global per field.
    Reads are replaced with per-field reads and `hw.struct_create`. Writes
    are replaced with `hw.struct_extract` per field and per-field writes.
  }];
}

#endif // SLKIT_DIALECT_VAR_PASSES_TD
