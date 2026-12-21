//===- AP.td - Arbitrary-precision values ------------------*- tablegen -*-===//
//
// The ap dialect holds integers of unbounded size, bitvectors whose width is
// a runtime value, and exact rationals. All operations are pure. Operations
// with a precondition produce an unspecified value when it is violated.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_DIALECT_AP_AP_TD
#define ISAKIT_DIALECT_AP_AP_TD

include "mlir/IR/AttrTypeBase.td"
include "mlir/IR/BuiltinAttributeInterfaces.td"
include "mlir/IR/BuiltinAttributes.td"
include "mlir/IR/EnumAttr.td"
include "mlir/IR/OpBase.td"
include "mlir/Interfaces/InferTypeOpInterface.td"
include "mlir/Interfaces/SideEffectInterfaces.td"

def AP_Dialect : Dialect {
  let name = "ap";
  let cppNamespace = "::isakit::ap";
  let summary = "Arbitrary-precision integers, bitvectors, and rationals";
  let dependentDialects = ["::mlir::arith::ArithDialect"];
  let useDefaultTypePrinterParser = 1;
  let useDefaultAttributePrinterParser = 1;
  let hasConstantMaterializer = 1;
}

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

class AP_Type<string name, string typeMnemonic> : TypeDef<AP_Dialect, name> {
  let mnemonic = typeMnemonic;
}

def AP_IntType : AP_Type<"Int", "int"> {
  let summary = "an integer of unbounded size";
}

def AP_BitsType : AP_Type<"Bits", "bits"> {
  let summary = "a bitvector whose width is a runtime value";
}

def AP_RealType : AP_Type<"Real", "real"> {
  let summary = "an exact rational";
}

//===----------------------------------------------------------------------===//
// Attributes
//===----------------------------------------------------------------------===//

def AP_IntAttr : AttrDef<AP_Dialect, "Int", [TypedAttrInterface]> {
  let mnemonic = "int";
  let summary = "an integer of unbounded size";
  let description = [{
    The value is stored with the fewest bits that represent it in two's
    complement, so that equal integers have equal attributes.
  }];
  let parameters = (ins APIntParameter<"value">:$value);
  let builders = [AttrBuilder<(ins "const ::llvm::APInt &":$value)>];
  let skipDefaultBuilders = 1;
  let hasCustomAssemblyFormat = 1;
  let extraClassDeclaration = [{
    ::mlir::Type getType() { return IntType::get(getContext()); }
  }];
}

def AP_RealAttr : AttrDef<AP_Dialect, "Real", [TypedAttrInterface]> {
  let mnemonic = "real";
  let summary = "an exact rational";
  let description = [{
    The value is a numerator and a positive denominator in lowest terms, each
    stored like the value of an integer attribute.
  }];
  let parameters = (ins APIntParameter<"numerator">:$numerator,
                        APIntParameter<"denominator">:$denominator);
  let builders = [AttrBuilder<(ins "const ::llvm::APInt &":$numerator,
                                   "const ::llvm::APInt &":$denominator)>];
  let skipDefaultBuilders = 1;
  let hasCustomAssemblyFormat = 1;
  let extraClassDeclaration = [{
    ::mlir::Type getType() { return RealType::get(getContext()); }
  }];
}

def AP_BitsAttr : AttrDef<AP_Dialect, "Bits", [TypedAttrInterface]> {
  let mnemonic = "bits";
  let summary = "a bitvector";
  let description = [{
    A bitvector, whose width is the width of the APInt holding it. The
    attribute has its own kind, rather than being an integer attribute, so
    that patterns matching integer constants never take a bitvector of width
    one for a boolean.

    ```mlir
    #ap.bits<10 : i4>
    ```
  }];
  let parameters = (ins APIntParameter<"value">:$value);
  let hasCustomAssemblyFormat = 1;
  let extraClassDeclaration = [{
    ::mlir::Type getType() { return BitsType::get(getContext()); }
  }];
}

def AP_Predicate : I64EnumAttr<"Predicate", "comparison predicate", [
  I64EnumAttrCase<"eq", 0>,
  I64EnumAttrCase<"ne", 1>,
  I64EnumAttrCase<"lt", 2>,
  I64EnumAttrCase<"le", 3>,
  I64EnumAttrCase<"gt", 4>,
  I64EnumAttrCase<"ge", 5>
]> {
  let cppNamespace = "::isakit::ap";
}

//===----------------------------------------------------------------------===//
// Operations
//===----------------------------------------------------------------------===//

class AP_Op<string mnemonic, list<Trait> traits = []>
    : Op<AP_Dialect, mnemonic, !listconcat([Pure], traits)>;

class AP_BinaryOp<string mnemonic, Type type, list<Trait> traits = []>
    : AP_Op<mnemonic, traits> {
  let arguments = (ins type:$lhs, type:$rhs);
  let results = (outs type:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict";
  let hasFolder = 1;
}

class AP_UnaryOp<string mnemonic, Type operandType, Type resultType>
    : AP_Op<mnemonic> {
  let arguments = (ins operandType:$operand);
  let results = (outs resultType:$result);
  let assemblyFormat = "$operand attr-dict";
  let hasFolder = 1;
}

class AP_CmpOp<string mnemonic, Type type> : AP_Op<mnemonic> {
  let arguments = (ins AP_Predicate:$predicate, type:$lhs, type:$rhs);
  let results = (outs I1:$result);
  let assemblyFormat = "$predicate `,` $lhs `,` $rhs attr-dict";
  let hasFolder = 1;
}

// Integers.

def AP_IntConstantOp : AP_Op<"int.constant", [ConstantLike]> {
  let summary = "an integer constant";
  let arguments = (ins AP_IntAttr:$value);
  let results = (outs AP_IntType:$result);
  let hasCustomAssemblyFormat = 1;
  let hasFolder = 1;
}

def AP_IntAddOp : AP_BinaryOp<"int.add", AP_IntType, [Commutative]> {
  let summary = "integer addition";
}

def AP_IntSubOp : AP_BinaryOp<"int.sub", AP_IntType> {
  let summary = "integer subtraction";
}

def AP_IntMulOp : AP_BinaryOp<"int.mul", AP_IntType, [Commutative]> {
  let summary = "integer multiplication";
}

def AP_IntNegOp : AP_UnaryOp<"int.neg", AP_IntType, AP_IntType> {
  let summary = "integer negation";
}

def AP_IntDivOp : AP_BinaryOp<"int.div", AP_IntType> {
  let summary = "exact integer division";
  let description = [{
    The exact quotient. The precondition is that the divisor is positive and
    divides the dividend.
  }];
}

def AP_IntFDivOp : AP_BinaryOp<"int.fdiv", AP_IntType> {
  let summary = "integer division rounded towards minus infinity";
  let description = "The precondition is that the divisor is positive.";
}

def AP_IntModOp : AP_BinaryOp<"int.mod", AP_IntType> {
  let summary = "remainder of the rounded-down division";
  let description = [{
    The remainder `lhs - rhs * fdiv(lhs, rhs)`, which lies in `[0, rhs)`. The
    precondition is that the divisor is positive.
  }];
}

def AP_IntPowOp : AP_BinaryOp<"int.pow", AP_IntType> {
  let summary = "integer exponentiation";
  let description = "The precondition is that the exponent is not negative.";
}

def AP_IntShlOp : AP_BinaryOp<"int.shl", AP_IntType> {
  let summary = "multiplication by a power of two";
  let description = "The precondition is that the shift is not negative.";
}

def AP_IntShrOp : AP_BinaryOp<"int.shr", AP_IntType> {
  let summary = "rounded-down division by a power of two";
  let description = "The precondition is that the shift is not negative.";
}

def AP_IntCmpOp : AP_CmpOp<"int.cmp", AP_IntType> {
  let summary = "integer comparison";
}

def AP_IntExtractOp : AP_Op<"int.extract"> {
  let summary = "bits of the two's complement of an integer";
  let description = [{
    The bits `[lo, lo + width)` of the two's complement representation of the
    integer, which extends infinitely to the left. The precondition is that
    `lo` and `width` are not negative.
  }];
  let arguments = (ins AP_IntType:$value, AP_IntType:$lo, AP_IntType:$width);
  let results = (outs AP_BitsType:$result);
  let assemblyFormat = "$value `,` $lo `,` $width attr-dict";
  let hasFolder = 1;
}

def AP_IntMinOp : AP_BinaryOp<"int.min", AP_IntType, [Commutative]> {
  let summary = "the smaller of two integers";
}

def AP_IntMaxOp : AP_BinaryOp<"int.max", AP_IntType, [Commutative]> {
  let summary = "the larger of two integers";
}

def AP_IntAbsOp : AP_UnaryOp<"int.abs", AP_IntType, AP_IntType> {
  let summary = "the absolute value of an integer";
}

def AP_IntFloorLog2Op : AP_UnaryOp<"int.floor_log2", AP_IntType, AP_IntType> {
  let summary = "the largest power of two not above an integer";
  let description = [{
    The largest `k` with `2^k <= value`. The precondition is that the value is
    positive.
  }];
}

def AP_IntAssumeOp : AP_Op<"int.assume"> {
  let summary = "an integer proved to lie in a set";
  let description = [{
    The operand, refined with the knowledge that it lies in the union of the
    inclusive ranges given by consecutive pairs of bounds. The type checker
    proved the property, so it holds in every program the type checker
    accepted. With `asserted`, the property follows from a check before the
    operation instead of the type of the operand, so the operand may lie
    outside the set where the operation is not reached.

    ```mlir
    %y = ap.int.assume %x in [%c0 to %c31, %c64 to %c64]
    %z = ap.int.assume %x in [%c0 to %c3] asserted
    ```
  }];
  let arguments = (ins AP_IntType:$value, Variadic<AP_IntType>:$bounds,
                   UnitAttr:$asserted);
  let results = (outs AP_IntType:$result);
  let hasCustomAssemblyFormat = 1;
  let hasVerifier = 1;
  let hasFolder = 1;
}

// Bitvectors.

def AP_BitsConstantOp : AP_Op<"bits.constant", [ConstantLike]> {
  let summary = "a bitvector constant";
  let description = [{
    The value prints as an unsigned integer followed by the width.

    ```mlir
    %c = ap.bits.constant 5 : i4
    ```
  }];
  let arguments = (ins AP_BitsAttr:$value);
  let results = (outs AP_BitsType:$result);
  let hasCustomAssemblyFormat = 1;
  let hasFolder = 1;
}

def AP_BitsWidthOp : AP_UnaryOp<"bits.width", AP_BitsType, AP_IntType> {
  let summary = "the width of a bitvector";
  let hasCanonicalizer = 1;
}

def AP_BitsAddOp : AP_BinaryOp<"bits.add", AP_BitsType, [Commutative]> {
  let summary = "addition modulo two to the width";
  let description = "The precondition is that the widths are equal.";
}

def AP_BitsSubOp : AP_BinaryOp<"bits.sub", AP_BitsType> {
  let summary = "subtraction modulo two to the width";
  let description = "The precondition is that the widths are equal.";
}

def AP_BitsAndOp : AP_BinaryOp<"bits.and", AP_BitsType, [Commutative]> {
  let summary = "bitwise and";
  let description = "The precondition is that the widths are equal.";
}

def AP_BitsOrOp : AP_BinaryOp<"bits.or", AP_BitsType, [Commutative]> {
  let summary = "bitwise or";
  let description = "The precondition is that the widths are equal.";
}

def AP_BitsXorOp : AP_BinaryOp<"bits.xor", AP_BitsType, [Commutative]> {
  let summary = "bitwise exclusive or";
  let description = "The precondition is that the widths are equal.";
}

def AP_BitsNotOp : AP_UnaryOp<"bits.not", AP_BitsType, AP_BitsType> {
  let summary = "bitwise complement";
}

def AP_BitsCmpOp : AP_CmpOp<"bits.cmp", AP_BitsType> {
  let summary = "bitvector equality";
  let description = [{
    The predicate is `eq` or `ne`. The precondition is that the widths are
    equal.
  }];
  let hasVerifier = 1;
}

def AP_BitsConcatOp : AP_Op<"bits.concat"> {
  let summary = "bitvector concatenation";
  let description = "The first operand holds the most significant bits.";
  let arguments = (ins Variadic<AP_BitsType>:$inputs);
  let results = (outs AP_BitsType:$result);
  let assemblyFormat = "$inputs attr-dict";
  let hasVerifier = 1;
  let hasFolder = 1;
}

class AP_BitsShiftOp<string mnemonic> : AP_Op<mnemonic> {
  let arguments = (ins AP_BitsType:$input, AP_IntType:$amount);
  let results = (outs AP_BitsType:$result);
  let assemblyFormat = "$input `,` $amount attr-dict";
  let hasFolder = 1;
}

def AP_BitsShlOp : AP_BitsShiftOp<"bits.shl"> {
  let summary = "a left shift";
  let description = [{
    The input shifted left by `amount` bits, which is zero when the amount is
    at least the width. The precondition is that the amount is not negative.
  }];
}

def AP_BitsLShrOp : AP_BitsShiftOp<"bits.lshr"> {
  let summary = "a logical right shift";
  let description = [{
    The input shifted right by `amount` bits with zeros shifted in, which is
    zero when the amount is at least the width. The precondition is that the
    amount is not negative.
  }];
}

def AP_BitsAShrOp : AP_BitsShiftOp<"bits.ashr"> {
  let summary = "an arithmetic right shift";
  let description = [{
    The input shifted right by `amount` bits with copies of the sign bit
    shifted in, which is all sign bits when the amount is at least the width.
    The precondition is that the amount is not negative.
  }];
}

def AP_BitsRotrOp : AP_BitsShiftOp<"bits.rotr"> {
  let summary = "a right rotation";
  let description = [{
    The input rotated right by `amount` modulo the width. A bitvector of width
    zero is unchanged. The precondition is that the amount is not negative.
  }];
}

def AP_BitsRotlOp : AP_BitsShiftOp<"bits.rotl"> {
  let summary = "a left rotation";
  let description = [{
    The input rotated left by `amount` modulo the width. A bitvector of width
    zero is unchanged. The precondition is that the amount is not negative.
  }];
}

class AP_BitsResizeOp<string mnemonic> : AP_Op<mnemonic> {
  let arguments = (ins AP_BitsType:$input, AP_IntType:$width);
  let results = (outs AP_BitsType:$result);
  let assemblyFormat = "$input `,` $width attr-dict";
  let hasFolder = 1;
}

def AP_BitsZExtOp : AP_BitsResizeOp<"bits.zext"> {
  let summary = "a zero extension";
  let description = [{
    The input extended with zeros to `width` bits. The precondition is that
    the width is at least the width of the input.
  }];
}

def AP_BitsSExtOp : AP_BitsResizeOp<"bits.sext"> {
  let summary = "a sign extension";
  let description = [{
    The input extended with copies of its sign bit to `width` bits. The
    precondition is that the input is not empty and that the width is at
    least the width of the input.
  }];
}

def AP_BitsReplicateOp : AP_BitsResizeOp<"bits.replicate"> {
  let summary = "copies of a bitvector";
  let description = [{
    Copies of the input concatenated to `width` bits. The precondition is that
    the width is a multiple of the width of the input, which must not be
    empty unless the width is zero.
  }];
}

def AP_BitsExtractOp : AP_Op<"bits.extract"> {
  let summary = "a slice of a bitvector";
  let description = [{
    The bits `[lo, lo + width)` of the input. The precondition is that `lo`
    and `width` are not negative and that `lo + width` does not exceed the
    width of the input.
  }];
  let arguments = (ins AP_BitsType:$input, AP_IntType:$lo, AP_IntType:$width);
  let results = (outs AP_BitsType:$result);
  let assemblyFormat = "$input `,` $lo `,` $width attr-dict";
  let hasFolder = 1;
}

def AP_BitsInsertOp : AP_Op<"bits.insert"> {
  let summary = "a bitvector with a slice replaced";
  let description = [{
    The input with the bits `[lo, lo + width(value))` replaced by the value.
    The precondition is that `lo` is not negative and that
    `lo + width(value)` does not exceed the width of the input.
  }];
  let arguments = (ins AP_BitsType:$input, AP_IntType:$lo,
                       AP_BitsType:$value);
  let results = (outs AP_BitsType:$result);
  let assemblyFormat = "$input `,` $lo `,` $value attr-dict";
  let hasFolder = 1;
}

def AP_BitsToUIntOp : AP_UnaryOp<"bits.to_uint", AP_BitsType, AP_IntType> {
  let summary = "the unsigned value of a bitvector";
}

def AP_BitsToSIntOp : AP_UnaryOp<"bits.to_sint", AP_BitsType, AP_IntType> {
  let summary = "the two's complement value of a bitvector";
  let description = "The precondition is that the width is positive.";
}

def AP_BitsHighestSetBitOp
    : AP_UnaryOp<"bits.highest_set_bit", AP_BitsType, AP_IntType> {
  let summary = "the position of the most significant set bit";
  let description = [{
    The position from zero of the most significant bit that is set, or -1
    when no bit is set.
  }];
}

def AP_BitsLowestSetBitOp
    : AP_UnaryOp<"bits.lowest_set_bit", AP_BitsType, AP_IntType> {
  let summary = "the position of the least significant set bit";
  let description = [{
    The position from zero of the least significant bit that is set, or the
    width when no bit is set.
  }];
}

def AP_BitsCountOnesOp
    : AP_UnaryOp<"bits.count_ones", AP_BitsType, AP_IntType> {
  let summary = "the number of set bits";
}

def AP_BitsClmulOp : AP_Op<"bits.clmul"> {
  let summary = "carry-less multiplication";
  let description = [{
    The product of the inputs as polynomials over GF(2), whose width is the
    sum of their widths: the exclusive or of `rhs`, zero extended to that
    width and shifted left by `i`, for each set bit `i` of `lhs`.
  }];
  let arguments = (ins AP_BitsType:$lhs, AP_BitsType:$rhs);
  let results = (outs AP_BitsType:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict";
  let hasFolder = 1;
}

def AP_BitsAssumeWidthOp : AP_Op<"bits.assume_width"> {
  let summary = "a bitvector proved to have a width";
  let description = [{
    The input, refined with the knowledge that its width is `width`. The type
    checker proved the property, or a check before the operation did with
    `asserted`.
  }];
  let arguments = (ins AP_BitsType:$input, AP_IntType:$width,
                   UnitAttr:$asserted);
  let results = (outs AP_BitsType:$result);
  let assemblyFormat =
      "$input `,` $width (`asserted` $asserted^)? attr-dict";
  let hasFolder = 1;
}

// Reals.

def AP_RealConstantOp : AP_Op<"real.constant", [ConstantLike]> {
  let summary = "a rational constant";
  let arguments = (ins AP_RealAttr:$value);
  let results = (outs AP_RealType:$result);
  let hasCustomAssemblyFormat = 1;
  let hasFolder = 1;
}

def AP_RealAddOp : AP_BinaryOp<"real.add", AP_RealType, [Commutative]> {
  let summary = "rational addition";
}

def AP_RealSubOp : AP_BinaryOp<"real.sub", AP_RealType> {
  let summary = "rational subtraction";
}

def AP_RealMulOp : AP_BinaryOp<"real.mul", AP_RealType, [Commutative]> {
  let summary = "rational multiplication";
}

def AP_RealNegOp : AP_UnaryOp<"real.neg", AP_RealType, AP_RealType> {
  let summary = "rational negation";
}

def AP_RealDivOp : AP_BinaryOp<"real.div", AP_RealType> {
  let summary = "rational division";
  let description = "The precondition is that the divisor is not zero.";
}

def AP_RealPowOp : AP_Op<"real.pow"> {
  let summary = "a rational raised to an integer power";
  let description = [{
    The precondition is that the base is not zero or the exponent is not
    negative.
  }];
  let arguments = (ins AP_RealType:$lhs, AP_IntType:$rhs);
  let results = (outs AP_RealType:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict";
  let hasFolder = 1;
}

def AP_RealCmpOp : AP_CmpOp<"real.cmp", AP_RealType> {
  let summary = "rational comparison";
}

def AP_RealFromIntOp : AP_UnaryOp<"real.from_int", AP_IntType, AP_RealType> {
  let summary = "an integer as a rational";
}

def AP_RealFloorOp : AP_UnaryOp<"real.floor", AP_RealType, AP_IntType> {
  let summary = "a rational rounded towards minus infinity";
}

def AP_RealCeilOp : AP_UnaryOp<"real.ceil", AP_RealType, AP_IntType> {
  let summary = "a rational rounded towards plus infinity";
}

def AP_RealTruncOp : AP_UnaryOp<"real.trunc", AP_RealType, AP_IntType> {
  let summary = "a rational rounded towards zero";
}

def AP_RealILog2Op : AP_UnaryOp<"real.ilog2", AP_RealType, AP_IntType> {
  let summary = "the floor of the base-2 logarithm of the absolute value";
  let description = "The precondition is that the operand is not zero.";
}

#endif // ISAKIT_DIALECT_AP_AP_TD
