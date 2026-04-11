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
    Represents a mathematical integer (Z). Optionally carries a static
    constraint set describing the possible values. The constraint set is a
    sorted, non-overlapping list of [lo, hi] inclusive range pairs.

    Examples:
    ```mlir
    !ap.int                     // unconstrained
    !ap.int<8>                  // exactly 8
    !ap.int<32, 64>             // exactly 32 or 64
    !ap.int<0 to 255>             // range [0, 255]
    !ap.int<0 to 7, 16 to 23>       // disjoint ranges
    ```
  }];
  let parameters = (ins
    ArrayRefParameter<"int64_t", "constraint range bounds (lo/hi pairs)">:$constraintBounds
  );
  let hasCustomAssemblyFormat = 1;
  let genVerifyDecl = 1;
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
