#ifndef SLKIT_DIALECT_AP_APOPS_TD
#define SLKIT_DIALECT_AP_APOPS_TD

include "slkit/Dialect/AP/APDialect.td"
include "slkit/Dialect/AP/APTypes.td"
include "slkit/Dialect/AP/APAttributes.td"
include "mlir/Interfaces/SideEffectInterfaces.td"
include "mlir/IR/OpBase.td"

def SameOperandsAndResultType
    : NativeOpTrait<"SameOperandsAndResultType">;

// Constants

def AP_ConstantOp : APOp<"constant", [ConstantLike, Pure]> {
  let summary = "Arbitrary-precision integer constant";
  let description = [{
    Produces an arbitrary-precision integer value from an integer literal.

    Example:
    ```mlir
    %a = ap.constant 42 : !ap.int
    %b = ap.constant -99999999999999999999 : !ap.int
    ```
  }];

  let arguments = (ins APIntAttr:$value);
  let results = (outs APIntLike:$result);

  let hasCustomAssemblyFormat = 1;
  let hasFolder = 1;
}

def AP_RConstantOp : APOp<"rconstant", [ConstantLike, Pure]> {
  let summary = "Arbitrary-precision rational constant";
  let description = [{
    Produces an exact rational value from a numerator/denominator pair.

    Example:
    ```mlir
    %r = ap.rconstant 3 / 7 : !ap.real
    ```
  }];

  let arguments = (ins AP_RationalAttrConstraint:$value);
  let results = (outs APRealLike:$result);

  let hasCustomAssemblyFormat = 1;
  let hasFolder = 1;
}

// Integer binary arithmetic

class AP_IntBinaryOp<string mnemonic, list<Trait> traits = []>
    : APOp<mnemonic, traits # [Pure]> {
  let arguments = (ins APIntLike:$lhs, APIntLike:$rhs);
  let results = (outs APIntLike:$result);
  let assemblyFormat =
    "$lhs `,` $rhs attr-dict `:` functional-type(operands, results)";
  let hasFolder = 1;
}

def AP_AddIOp      : AP_IntBinaryOp<"addi"> {
  let summary = "Integer addition";
}
def AP_SubIOp      : AP_IntBinaryOp<"subi"> {
  let summary = "Integer subtraction";
}
def AP_MulIOp      : AP_IntBinaryOp<"muli"> {
  let summary = "Integer multiplication";
}
def AP_DivIOp      : AP_IntBinaryOp<"divi"> {
  let summary = "Truncating division (toward zero)";
}
def AP_FloorDivIOp : AP_IntBinaryOp<"floordivi"> {
  let summary = "Floor division (toward -inf)";
}
def AP_CeilDivIOp  : AP_IntBinaryOp<"ceildivi"> {
  let summary = "Ceiling division (toward +inf)";
}
def AP_RemIOp      : AP_IntBinaryOp<"remi"> {
  let summary = "Remainder (sign follows dividend)";
}
def AP_ModIOp      : AP_IntBinaryOp<"modi"> {
  let summary = "Modulo (always non-negative)";
}
def AP_PowIOp      : AP_IntBinaryOp<"powi"> {
  let summary = "Integer exponentiation";
}
def AP_ShlIOp      : AP_IntBinaryOp<"shli"> {
  let summary = "Left shift (multiply by 2^k)";
}
def AP_ShrIOp      : AP_IntBinaryOp<"shri"> {
  let summary = "Arithmetic right shift (floor divide by 2^k)";
}
def AP_MinIOp      : AP_IntBinaryOp<"mini"> {
  let summary = "Integer minimum";
}
def AP_MaxIOp      : AP_IntBinaryOp<"maxi"> {
  let summary = "Integer maximum";
}

// Integer unary ops

class AP_IntUnaryOp<string mnemonic, list<Trait> traits = []>
    : APOp<mnemonic, traits # [Pure]> {
  let arguments = (ins APIntLike:$input);
  let results = (outs APIntLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` functional-type(operands, results)";
  let hasFolder = 1;
}

def AP_NegIOp : AP_IntUnaryOp<"negi"> {
  let summary = "Integer negation";
}
def AP_AbsIOp : AP_IntUnaryOp<"absi"> {
  let summary = "Integer absolute value";
}

// Integer comparison

def AP_CmpIOp : APOp<"cmpi", [Pure]> {
  let summary = "Integer comparison";
  let description = [{
    Compares two arbitrary-precision integers using the given predicate.
    Returns an i1 result.

    Example:
    ```mlir
    %r = ap.cmpi lt, %a, %b : (!ap.int, !ap.int)
    ```
  }];

  let arguments = (ins PredicateAttr:$predicate, APIntLike:$lhs, APIntLike:$rhs);
  let results = (outs I1:$result);
  let assemblyFormat =
    "$predicate `,` $lhs `,` $rhs attr-dict `:` `(` type($lhs) `,` type($rhs) `)`";
  let hasFolder = 1;
}

// Real binary arithmetic

class AP_RealBinaryOp<string mnemonic, list<Trait> traits = []>
    : APOp<mnemonic, traits # [Pure, SameOperandsAndResultType]> {
  let arguments = (ins APRealLike:$lhs, APRealLike:$rhs);
  let results = (outs APRealLike:$result);
  let assemblyFormat =
    "$lhs `,` $rhs attr-dict `:` type($lhs)";
  let hasFolder = 1;
}

def AP_AddROp : AP_RealBinaryOp<"addr"> {
  let summary = "Real addition";
}
def AP_SubROp : AP_RealBinaryOp<"subr"> {
  let summary = "Real subtraction";
}
def AP_MulROp : AP_RealBinaryOp<"mulr"> {
  let summary = "Real multiplication";
}
def AP_DivROp : AP_RealBinaryOp<"divr"> {
  let summary = "Real division";
}
def AP_MinROp : AP_RealBinaryOp<"minr"> {
  let summary = "Real minimum";
}
def AP_MaxROp : AP_RealBinaryOp<"maxr"> {
  let summary = "Real maximum";
}

// Real unary ops

class AP_RealUnaryOp<string mnemonic, list<Trait> traits = []>
    : APOp<mnemonic, traits # [Pure, SameOperandsAndResultType]> {
  let arguments = (ins APRealLike:$input);
  let results = (outs APRealLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($result)";
  let hasFolder = 1;
}

def AP_NegROp : AP_RealUnaryOp<"negr"> {
  let summary = "Real negation";
}
def AP_AbsROp : AP_RealUnaryOp<"absr"> {
  let summary = "Real absolute value";
}

// Real power (integer exponent)

def AP_PowROp : APOp<"powr", [Pure]> {
  let summary = "Real exponentiation (integer exponent)";
  let arguments = (ins APRealLike:$base, APIntLike:$exponent);
  let results = (outs APRealLike:$result);
  let assemblyFormat =
    "$base `,` $exponent attr-dict `:` type($base) `,` type($exponent)"
    " `->` type($result)";
  let hasFolder = 1;
}

// Real comparison

def AP_CmpROp : APOp<"cmpr", [Pure, SameTypeOperands]> {
  let summary = "Real comparison";
  let arguments = (ins PredicateAttr:$predicate, APRealLike:$lhs, APRealLike:$rhs);
  let results = (outs I1:$result);
  let assemblyFormat =
    "$predicate `,` $lhs `,` $rhs attr-dict `:` type($lhs)";
  let hasFolder = 1;
}

// Conversions

def AP_IntToRealOp : APOp<"int_to_real", [Pure]> {
  let summary = "Convert integer to real (exact)";
  let arguments = (ins APIntLike:$input);
  let results = (outs APRealLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def AP_RealToIntOp : APOp<"real_to_int", [Pure]> {
  let summary = "Convert real to integer with rounding";
  let arguments = (ins APRealLike:$input, RoundingModeAttr:$rounding_mode);
  let results = (outs APIntLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def AP_ExtSIOp : APOp<"extsi", [Pure]> {
  let summary = "Signed fixed-width to AP integer";
  let arguments = (ins SignlessIntegerLike:$input);
  let results = (outs APIntLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def AP_ExtUIOp : APOp<"extui", [Pure]> {
  let summary = "Unsigned fixed-width to AP integer";
  let arguments = (ins SignlessIntegerLike:$input);
  let results = (outs APIntLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def AP_TruncIOp : APOp<"trunci", [Pure]> {
  let summary = "Modular reduction to fixed-width";
  let arguments = (ins APIntLike:$input);
  let results = (outs SignlessIntegerLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def AP_IndexCastOp : APOp<"index_cast", [Pure]> {
  let summary = "Cast index to AP integer";
  let arguments = (ins Index:$input);
  let results = (outs APIntLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def AP_ToIndexOp : APOp<"to_index", [Pure]> {
  let summary = "Cast AP integer to index with bounds check";
  let description = [{
    Converts an arbitrary-precision integer to an index value. The value must
    be non-negative and fit in the target platform's index width; a runtime
    error is raised if the value is out of bounds. Used when an AP integer is
    needed as a size or width (e.g., for `dyn.zeros`).

    Example:
    ```mlir
    %idx = ap.to_index %n : !ap.int -> index
    ```
  }];
  let arguments = (ins APIntLike:$input);
  let results = (outs Index:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
  let hasCanonicalizer = 1;
}

// Arbitrary value constructors

def AP_ArbitraryOp : APOp<"arbitrary", [Pure]> {
  let summary = "Non-deterministic integer";
  let description = [{
    Produces a valid but unspecified arbitrary-precision integer.
    Lowers per-backend: free variable for SMT, undef for LLVM, zero for
    simulation.

    Example:
    ```mlir
    %x = ap.arbitrary : !ap.int
    ```
  }];

  let results = (outs APIntLike:$result);
  let assemblyFormat = "attr-dict `:` type($result)";
}

def AP_RArbitraryOp : APOp<"rarbitrary", [Pure]> {
  let summary = "Non-deterministic real";
  let description = [{
    Produces a valid but unspecified exact rational value.

    Example:
    ```mlir
    %r = ap.rarbitrary : !ap.real
    ```
  }];

  let results = (outs APRealLike:$result);
  let assemblyFormat = "attr-dict `:` type($result)";
}

// Constraint operation

def AP_ConstrainOp : APOp<"constrain", [Pure, AttrSizedOperandSegments]> {
  let summary = "Assert value satisfies constraint";
  let description = [{
    Asserts that the input integer belongs to the union of the given exact
    values and inclusive ranges. The result is the same value with the
    constraint attached for analysis purposes. Lowers to a runtime check
    or is elided if provably safe.

    The op takes one input value, a variadic list of exact values, and a
    variadic list of range bounds (lo/hi pairs).

    Example:
    ```mlir
    %x = ap.constrain %v, {%c4, %c8} : !ap.int
    %y = ap.constrain %v, [%c0, %c255] : !ap.int
    %z = ap.constrain %v, {%c7}, [%c1, %c5], [%c20, %N] : !ap.int
    ```
  }];

  let arguments = (ins
    APIntLike:$input,
    Variadic<APIntLike>:$exactValues,
    Variadic<APIntLike>:$rangeBounds
  );
  let results = (outs APIntLike:$result);

  let hasCustomAssemblyFormat = 1;
  let hasVerifier = 1;
}

// Bitvector constants

def AP_BitsConstantOp : APOp<"bits.constant", [ConstantLike, Pure]> {
  let summary = "Constant bitvector from bit array";
  let description = [{
    Create a constant bitvector from a bit array attribute.

    Example:
    ```mlir
    %0 = ap.bits.constant dense<[1, 0, 1, 1]> : !ap.bits
    ```
  }];

  let arguments = (ins APIntAttr:$value);
  let results = (outs APBitsLike:$result);

  let hasCustomAssemblyFormat = 1;
  let hasFolder = 1;
}

// Bitvector construction and query

def AP_BitsZerosOp : APOp<"bits.zeros", [Pure]> {
  let summary = "All-zero bitvector of given width";
  let arguments = (ins Index:$width);
  let results = (outs APBitsLike:$result);
  let assemblyFormat = "$width attr-dict `:` type($result)";
}

def AP_BitsOnesOp : APOp<"bits.ones", [Pure]> {
  let summary = "All-one bitvector of given width";
  let arguments = (ins Index:$width);
  let results = (outs APBitsLike:$result);
  let assemblyFormat = "$width attr-dict `:` type($result)";
}

def AP_BitsWidthOp : APOp<"bits.width", [Pure]> {
  let summary = "Runtime width of a bitvector";
  let arguments = (ins APBitsLike:$bv);
  let results = (outs Index:$result);
  let assemblyFormat = "$bv attr-dict `:` type($result)";
}

// Bitvector arithmetic

class AP_BitsBinaryOp<string mnemonic, list<Trait> traits = []>
    : APOp<mnemonic, traits # [Pure, SameOperandsAndResultType]> {
  let arguments = (ins APBitsLike:$lhs, APBitsLike:$rhs);
  let results = (outs APBitsLike:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` type($result)";
}

def AP_BitsAddOp  : AP_BitsBinaryOp<"bits.add", [Commutative]> {
  let summary = "Modular addition";
}
def AP_BitsMulOp  : AP_BitsBinaryOp<"bits.mul", [Commutative]> {
  let summary = "Modular multiplication";
}
def AP_BitsSubOp  : AP_BitsBinaryOp<"bits.sub"> {
  let summary = "Modular subtraction";
}
def AP_BitsDivUOp : AP_BitsBinaryOp<"bits.divu"> {
  let summary = "Unsigned division";
}
def AP_BitsDivSOp : AP_BitsBinaryOp<"bits.divs"> {
  let summary = "Signed division";
}
def AP_BitsModUOp : AP_BitsBinaryOp<"bits.modu"> {
  let summary = "Unsigned modulo";
}
def AP_BitsModSOp : AP_BitsBinaryOp<"bits.mods"> {
  let summary = "Signed modulo";
}

// Bitvector bitwise

def AP_BitsAndOp : AP_BitsBinaryOp<"bits.and", [Commutative]> {
  let summary = "Bitwise AND";
}
def AP_BitsOrOp  : AP_BitsBinaryOp<"bits.or", [Commutative]> {
  let summary = "Bitwise OR";
}
def AP_BitsXorOp : AP_BitsBinaryOp<"bits.xor", [Commutative]> {
  let summary = "Bitwise XOR";
}

def AP_BitsNotOp : APOp<"bits.not", [Pure, SameOperandsAndResultType]> {
  let summary = "Bitwise complement";
  let arguments = (ins APBitsLike:$input);
  let results = (outs APBitsLike:$result);
  let assemblyFormat = "$input attr-dict `:` type($result)";
}

// Bitvector shifts

class AP_BitsShiftOp<string mnemonic, list<Trait> traits = []>
    : APOp<mnemonic, traits # [Pure]> {
  let arguments = (ins APBitsLike:$bv, Index:$amount);
  let results = (outs APBitsLike:$result);
  let assemblyFormat = "$bv `,` $amount attr-dict `:` type($result)";
}

def AP_BitsShlOp  : AP_BitsShiftOp<"bits.shl"> {
  let summary = "Shift left";
}
def AP_BitsLShrOp : AP_BitsShiftOp<"bits.lshr"> {
  let summary = "Logical shift right";
}
def AP_BitsAShrOp : AP_BitsShiftOp<"bits.ashr"> {
  let summary = "Arithmetic shift right";
}

// Bitvector comparison

def AP_BitsICmpOp : APOp<"bits.icmp", [Pure, SameTypeOperands]> {
  let summary = "Bitvector comparison";
  let description = [{
    Compare two same-width bitvectors using the given predicate.
    Returns `i1`.

    Example:
    ```mlir
    %0 = ap.bits.icmp eq %a, %b : !ap.bits
    ```
  }];

  let arguments = (ins BitsICmpPredicateAttr:$predicate,
                       APBitsLike:$lhs, APBitsLike:$rhs);
  let results = (outs I1:$result);
  let assemblyFormat =
    "$predicate $lhs `,` $rhs attr-dict `:` type($lhs)";
}

// Bit manipulation

def AP_BitsExtractOp : APOp<"bits.extract", [Pure]> {
  let summary = "Extract a contiguous range of bits";
  let arguments = (ins APBitsLike:$bv, Index:$offset, Index:$length);
  let results = (outs APBitsLike:$result);
  let assemblyFormat =
    "$bv `,` $offset `,` $length attr-dict `:` type($result)";
}

def AP_BitsInjectOp : APOp<"bits.inject", [Pure]> {
  let summary = "Replace a contiguous range of bits";
  let arguments = (ins APBitsLike:$bv, Index:$offset, APBitsLike:$val);
  let results = (outs APBitsLike:$result);
  let assemblyFormat =
    "$bv `,` $offset `,` $val attr-dict `:` type($result)";
}

def AP_BitsConcatOp : APOp<"bits.concat", [Pure]> {
  let summary = "Concatenate bitvectors (MSB-first)";
  let description = [{
    Concatenate bitvectors. The result width is the sum of the input widths.
    Operands are ordered MSB-first (matching `comb.concat` convention).

    Example:
    ```mlir
    %0 = ap.bits.concat %hi, %lo : !ap.bits
    ```
  }];
  let arguments = (ins Variadic<APBitsLike>:$inputs);
  let results = (outs APBitsLike:$result);
  let assemblyFormat = "$inputs attr-dict `:` type($result)";
  let hasVerifier = 1;
}

def AP_BitsReplicateOp : APOp<"bits.replicate", [Pure]> {
  let summary = "Replicate a bitvector N times";
  let arguments = (ins APBitsLike:$bv, Index:$count);
  let results = (outs APBitsLike:$result);
  let assemblyFormat = "$bv `,` $count attr-dict `:` type($result)";
}

def AP_BitsReverseOp : APOp<"bits.reverse", [Pure, SameOperandsAndResultType]> {
  let summary = "Reverse bit order";
  let arguments = (ins APBitsLike:$bv);
  let results = (outs APBitsLike:$result);
  let assemblyFormat = "$bv attr-dict `:` type($result)";
}

def AP_BitsParityOp : APOp<"bits.parity", [Pure]> {
  let summary = "Bitwise parity (XOR reduction)";
  let arguments = (ins APBitsLike:$bv);
  let results = (outs I1:$result);
  let assemblyFormat = "$bv attr-dict `:` type($result)";
}

// Bitvector size changes

class AP_BitsSizeChangeOp<string mnemonic, list<Trait> traits = []>
    : APOp<mnemonic, traits # [Pure]> {
  let arguments = (ins APBitsLike:$bv, Index:$width);
  let results = (outs APBitsLike:$result);
  let assemblyFormat = "$bv `,` $width attr-dict `:` type($result)";
}

def AP_BitsZextOp  : AP_BitsSizeChangeOp<"bits.zext"> {
  let summary = "Zero-extend to a wider width";
}
def AP_BitsSextOp  : AP_BitsSizeChangeOp<"bits.sext"> {
  let summary = "Sign-extend to a wider width";
}
def AP_BitsTruncOp : AP_BitsSizeChangeOp<"bits.trunc"> {
  let summary = "Truncate to a narrower width";
}

// Bitvector conversions

def AP_BitsFromStaticOp : APOp<"bits.from_static", [Pure]> {
  let summary = "Convert static iN to dynamic bits";
  let arguments = (ins SignlessIntegerLike:$input);
  let results = (outs APBitsLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def AP_BitsToStaticOp : APOp<"bits.to_static", [Pure]> {
  let summary = "Convert dynamic bits to static iN";
  let arguments = (ins APBitsLike:$input);
  let results = (outs SignlessIntegerLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def AP_BitsFromIntOp : APOp<"bits.from_int", [Pure]> {
  let summary = "Convert arbitrary-precision integer to bitvector";
  let arguments = (ins APIntLike:$val, Index:$width);
  let results = (outs APBitsLike:$result);
  let assemblyFormat =
    "$val `,` $width attr-dict `:`"
    " `(` type($val) `,` type($width) `)` `->` type($result)";
}

def AP_BitsToUintOp : APOp<"bits.to_uint", [Pure]> {
  let summary = "Interpret bitvector as unsigned AP integer";
  let arguments = (ins APBitsLike:$input);
  let results = (outs APIntLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
}

def AP_BitsToSintOp : APOp<"bits.to_sint", [Pure]> {
  let summary = "Interpret bitvector as signed AP integer";
  let arguments = (ins APBitsLike:$input);
  let results = (outs APIntLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
}

// Bitvector constraints

def AP_BitsConstrainOp : APOp<"bits.constrain", [Pure]> {
  let summary = "Assert bitvector width";
  let description = [{
    Asserts that the bitvector has the given width. Used for width
    constraint tracking and optimization.

    Example:
    ```mlir
    %bv = ap.bits.constrain %raw, %c32 : !ap.bits
    ```
  }];
  let arguments = (ins APBitsLike:$input, Index:$width);
  let results = (outs APBitsLike:$result);
  let assemblyFormat = "$input `,` $width attr-dict `:` type($result)";
}

// Bitvector arbitrary values

def AP_BitsArbitraryOp : APOp<"bits.arbitrary", [Pure]> {
  let summary = "Non-deterministic bitvector of given width";
  let arguments = (ins Index:$width);
  let results = (outs APBitsLike:$result);
  let assemblyFormat = "$width attr-dict `:` type($result)";
}

def AP_BitsArbitraryStaticOp : APOp<"bits.arbitrary_static", [Pure]> {
  let summary = "Non-deterministic static bitvector";
  let results = (outs SignlessIntegerLike:$result);
  let assemblyFormat = "attr-dict `:` type($result)";
}

#endif // SLKIT_DIALECT_AP_APOPS_TD
