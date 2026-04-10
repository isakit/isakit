#ifndef SLKIT_DIALECT_ECF_ECFDIALECT_TD
#define SLKIT_DIALECT_ECF_ECFDIALECT_TD

include "mlir/IR/DialectBase.td"
include "mlir/IR/OpBase.td"

def ECFDialect : Dialect {
  let name = "ecf";
  let summary = "Exceptional control flow dialect";
  let description = [{
    The `ecf` dialect provides structured operations for exception handling:
    throwing, catching, and propagating exceptions. It is the high-level
    counterpart to LLVM's `invoke`/`landingpad` mechanism: where LLVM encodes
    exception flow as unstructured CFG edges, `ecf` preserves the nested
    try/catch/throw structure.
  }];
  let cppNamespace = "::slkit::ecf";
}

class ECFOp<string mnemonic, list<Trait> traits = []> :
    Op<ECFDialect, mnemonic, traits>;

#endif // SLKIT_DIALECT_ECF_ECFDIALECT_TD
