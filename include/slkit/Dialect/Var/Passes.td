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

def VarGlobalSROA : Pass<"var-global-sroa", "mlir::ModuleOp"> {
  let summary = "Decompose private globals of aggregate type";
  let description = [{
    Replace private globals of `!hw.struct` type with one global per field.
    Reads are replaced with per-field reads and `hw.struct_create`. Writes
    are replaced with `hw.struct_extract` per field and per-field writes.
  }];
}

#endif // SLKIT_DIALECT_VAR_PASSES_TD
