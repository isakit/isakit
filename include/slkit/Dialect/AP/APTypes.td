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
    Represents a mathematical integer (Z). An optional constraint parameter
    restricts the value set to a discrete set of values or an inclusive range.

    Example:
    ```mlir
    !ap.int               // unconstrained (full Z)
    !ap.int<1, 2, 3>      // constrained to the set {1, 2, 3}
    !ap.int<[0, 255]>     // constrained to the range [0, 255]
    ```
  }];

  let parameters = (ins
    DefaultValuedParameter<"bool", "false">:$isRange,
    ArrayRefParameter<"int64_t", "constraint values">:$values
  );

  let hasCustomAssemblyFormat = 1;

  let extraClassDeclaration = [{
    static IntType get(::mlir::MLIRContext *context) {
      return get(context, /*isRange=*/false, /*values=*/{});
    }

    /// Returns true if this type has a constraint (set or range).
    bool isConstrained() const { return !getValues().empty(); }

    /// Returns true if the constraint is a set of discrete values.
    bool isSet() const { return !getIsRange() && !getValues().empty(); }

    /// Returns true if the constraint is a range [lo, hi].
    bool isRange() const { return getIsRange(); }

    /// For a range constraint, returns the lower bound.
    int64_t getRangeLo() const {
      assert(isRange());
      return getValues()[0];
    }

    /// For a range constraint, returns the upper bound.
    int64_t getRangeHi() const {
      assert(isRange());
      return getValues()[1];
    }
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
    Represents an unsigned bitvector. An optional width parameter specifies
    the bit width. This is the dynamic-width counterpart to MLIR's builtin
    `iN`: where `iN` encodes width in the type system, `!ap.bits` tracks
    width via an optional type parameter.

    Example:
    ```mlir
    !ap.bits           // unconstrained width
    !ap.bits<32>       // 32-bit bitvector
    ```
  }];

  let parameters = (ins DefaultValuedParameter<"int64_t", "0">:$width);

  let hasCustomAssemblyFormat = 1;

  let extraClassDeclaration = [{
    static BitsType get(::mlir::MLIRContext *context) {
      return get(context, /*width=*/0);
    }

    /// Returns true if this type has a known width.
    bool isConstrained() const { return getWidth() != 0; }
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
    "AP bits type">,
  BuildableType<"::slkit::ap::BitsType::get($_builder.getContext())">;

#endif // SLKIT_DIALECT_AP_APTYPES_TD
