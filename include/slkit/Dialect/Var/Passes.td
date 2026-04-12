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
    Replace private globals whose type implements `DestructurableTypeInterface`
    (e.g., `!hw.struct`) with one global per sub-element. Reads are replaced
    with per-field reads and a reconstruction of the aggregate. Writes are
    replaced with field extractions and per-field writes.
  }];
}

#endif // SLKIT_DIALECT_VAR_PASSES_TD
