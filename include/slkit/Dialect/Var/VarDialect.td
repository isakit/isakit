#ifndef SLKIT_DIALECT_VAR_VARDIALECT_TD
#define SLKIT_DIALECT_VAR_VARDIALECT_TD

include "mlir/IR/DialectBase.td"
include "mlir/IR/OpBase.td"

def Var_Dialect : Dialect {
  let name = "var";
  let summary = "Mutable variable dialect";
  let description = [{
    The `var` dialect provides operations for mutable local and global
    variables. It is not specific to any source language -- any imperative
    frontend can use it to represent mutable state before promoting to SSA.
    Local variable ops implement MLIR's mem2reg interfaces, enabling automatic
    promotion to SSA values.
  }];
  let cppNamespace = "::slkit::var";
  let useDefaultTypePrinterParser = 1;
}

class VarOp<string mnemonic, list<Trait> traits = []> :
    Op<Var_Dialect, mnemonic, traits>;

#endif // SLKIT_DIALECT_VAR_VARDIALECT_TD
