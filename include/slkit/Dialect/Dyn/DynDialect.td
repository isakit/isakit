#ifndef SLKIT_DIALECT_DYN_DYNDIALECT_TD
#define SLKIT_DIALECT_DYN_DYNDIALECT_TD

include "mlir/IR/DialectBase.td"
include "mlir/IR/OpBase.td"

def Dyn_Dialect : Dialect {
  let name = "dyn";
  let summary = "Dynamic bitvector dialect";
  let description = [{
    The `dyn` dialect provides operations on dynamically-sized bitvectors.
    It is the dynamic-width counterpart to CIRCT's `comb` dialect: where
    `comb` encodes bitvector width in the MLIR type system (e.g., `i32`),
    `dyn` tracks width at runtime.
  }];
  let cppNamespace = "::slkit::dyn";

  let useDefaultTypePrinterParser = 1;
  let useDefaultAttributePrinterParser = 1;
  let hasConstantMaterializer = 1;
}

class DynOp<string mnemonic, list<Trait> traits = []> :
    Op<Dyn_Dialect, mnemonic, traits>;

#endif // SLKIT_DIALECT_DYN_DYNDIALECT_TD
