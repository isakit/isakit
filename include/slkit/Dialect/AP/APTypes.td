#ifndef SLKIT_DIALECT_AP_APTYPES_TD
#define SLKIT_DIALECT_AP_APTYPES_TD

include "slkit/Dialect/AP/APDialect.td"
include "mlir/IR/AttrTypeBase.td"

class AP_Type<string name, string typeMnemonic, list<Trait> traits = []>
    : TypeDef<AP_Dialect, name, traits> {
  let mnemonic = typeMnemonic;
}

def AP_IntType : AP_Type<"Int", "int"> {
  let summary = "Arbitrary-precision integer type";
  let description = [{
    Represents a mathematical integer (Z). Constraints on the value set are
    expressed as `ap.constrain` operations, not as type parameters.

    Example:
    ```mlir
    !ap.int
    ```
  }];
}

def AP_RealType : AP_Type<"Real", "real"> {
  let summary = "Arbitrary-precision real type";
  let description = [{
    Represents an exact rational number (Q). No constraint variant.
  }];
}

// Type constraints

def APIntLike : Type<
  CPred<"mlir::isa<::slkit::ap::IntType>($_self)">,
  "AP integer type">;

def APRealLike : Type<
  CPred<"mlir::isa<::slkit::ap::RealType>($_self)">,
  "AP real type">;

#endif // SLKIT_DIALECT_AP_APTYPES_TD
