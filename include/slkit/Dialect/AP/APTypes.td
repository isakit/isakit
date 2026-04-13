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

def AP_BitsType : AP_Type<"Bits", "bits"> {
  let summary = "Arbitrary-width bitvector type";
  let description = [{
    Represents an unsigned bitvector whose width may or may not be statically
    known. This is the dynamic-width counterpart to MLIR's builtin `iN`: where
    `iN` encodes width in the type system, `!ap.bits` tracks width via
    constraints.

    Example:
    ```mlir
    !ap.bits
    ```
  }];
}

// Type constraints

def APIntLike : Type<
  CPred<"mlir::isa<::slkit::ap::IntType>($_self)">,
  "AP integer type">;

def APRealLike : Type<
  CPred<"mlir::isa<::slkit::ap::RealType>($_self)">,
  "AP real type">;

def APBitsLike : Type<
    CPred<"mlir::isa<::slkit::ap::BitsType>($_self)">,
    "AP bits type",
    "::slkit::ap::BitsType">,
  BuildableType<"::slkit::ap::BitsType::get($_builder.getContext())">;

#endif // SLKIT_DIALECT_AP_APTYPES_TD
