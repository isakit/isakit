#ifndef SLKIT_DIALECT_AP_APDIALECT_TD
#define SLKIT_DIALECT_AP_APDIALECT_TD

include "mlir/IR/DialectBase.td"
include "mlir/IR/OpBase.td"

def AP_Dialect : Dialect {
  let name = "ap";
  let summary = "Arbitrary-precision arithmetic dialect";
  let description = [{
    The `ap` dialect provides operations on arbitrary-precision integers and
    reals. It is the arbitrary-precision analog of MLIR's `arith` dialect:
    same role, same conventions, but without fixed-width constraints. It is
    not specific to any source language.
  }];
  let cppNamespace = "::slkit::ap";

  let useDefaultTypePrinterParser = 1;
  let useDefaultAttributePrinterParser = 1;
  let hasConstantMaterializer = 1;
}

class APOp<string mnemonic, list<Trait> traits = []> :
    Op<AP_Dialect, mnemonic, traits>;

#endif // SLKIT_DIALECT_AP_APDIALECT_TD
