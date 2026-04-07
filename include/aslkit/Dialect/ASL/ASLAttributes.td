//===- ASLAttributes.td - ASL attribute definitions ----------*- tablegen -*-===//
//
// This file defines the attributes for the ASL dialect.
//
//===----------------------------------------------------------------------===//

#ifndef ASLKIT_DIALECT_ASL_ASLATTRIBUTES
#define ASLKIT_DIALECT_ASL_ASLATTRIBUTES

include "aslkit/Dialect/ASL/ASLDialect.td"
include "mlir/IR/AttrTypeBase.td"

// Base class for ASL attributes.
class ASL_Attr<string name, list<Trait> traits = []>
    : AttrDef<ASLDialect, name, traits> {
}

def ASL_RationalAttr : ASL_Attr<"Rational"> {
  let mnemonic = "rational";
  let summary = "Exact arbitrary-precision rational number (numerator/denominator)";
  let description = [{
    Represents an ASL `real` value as an exact rational number stored in
    reduced form: `gcd(|num|, den) == 1` and `den > 0`.

    Examples in MLIR assembly:
    ```
    asl.const.real 3 / 2     // the rational 3/2
    asl.const.real 7          // the integer 7 (denominator 1)
    asl.const.real -5 / 3    // negative rational
    ```
  }];
  let parameters = (ins
    APIntParameter<"numerator">:$numerator,
    APIntParameter<"denominator">:$denominator
  );
  let hasCustomAssemblyFormat = 1;
  let genVerifyDecl = 1;
  let extraClassDeclaration = [{
    /// Build a RationalAttr, normalizing to reduced form with positive
    /// denominator.
    static RationalAttr getNormalized(::mlir::MLIRContext *context,
                                      ::llvm::APInt num, ::llvm::APInt den);
  }];
}

#endif // ASLKIT_DIALECT_ASL_ASLATTRIBUTES
