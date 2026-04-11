#ifndef SLKIT_DIALECT_DYN_DYNTYPES_TD
#define SLKIT_DIALECT_DYN_DYNTYPES_TD

include "slkit/Dialect/Dyn/DynDialect.td"
include "mlir/IR/AttrTypeBase.td"

class Dyn_Type<string name, string typeMnemonic, list<Trait> traits = []>
    : TypeDef<Dyn_Dialect, name, traits> {
  let mnemonic = typeMnemonic;
}

def Dyn_BitsType : Dyn_Type<"Bits", "bits"> {
  let summary = "Dynamically-sized bitvector type";
  let description = [{
    A bitvector whose width is determined at runtime. If the width is
    statically known, prefer MLIR's built-in `iN` with `comb` ops instead.

    Example:
    ```mlir
    !dyn.bits
    ```
  }];
}

// Type constraint (also buildable so the declarative format can infer it).
def DynBitsLike : Type<
    CPred<"mlir::isa<::slkit::dyn::BitsType>($_self)">,
    "dyn bits type",
    "::slkit::dyn::BitsType">,
  BuildableType<"::slkit::dyn::BitsType::get($_builder.getContext())">;

#endif // SLKIT_DIALECT_DYN_DYNTYPES_TD
