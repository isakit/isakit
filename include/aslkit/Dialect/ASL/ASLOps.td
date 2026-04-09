//===- ASLOps.td - ASL operation definitions -----------------*- tablegen -*-===//
//
// This file defines the operations for the ASL dialect.
//
//===----------------------------------------------------------------------===//

#ifndef ASLKIT_DIALECT_ASL_ASLOPS
#define ASLKIT_DIALECT_ASL_ASLOPS

include "aslkit/Dialect/ASL/ASLDialect.td"
include "aslkit/Dialect/ASL/ASLTypes.td"
include "mlir/Interfaces/SideEffectInterfaces.td"
include "mlir/Interfaces/ControlFlowInterfaces.td"
include "mlir/Interfaces/InferTypeOpInterface.td"
include "mlir/IR/SymbolInterfaces.td"
include "mlir/Interfaces/MemorySlotInterfaces.td"

//===----------------------------------------------------------------------===//
// Base classes for common operation patterns
//===----------------------------------------------------------------------===//

// Pure binary op: both operands and result are the same type.
class ASL_SameTypeBinaryOp<string mnemonic, Type type, list<Trait> traits = []>
    : ASLOp<mnemonic, traits # [Pure, SameTypeOperands,
                                 SameOperandsAndResultType]> {
  let arguments = (ins type:$lhs, type:$rhs);
  let results = (outs type:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` type($result)";
  let hasFolder = 1;
}

// Pure unary op: operand and result are the same type.
class ASL_SameTypeUnaryOp<string mnemonic, Type type, list<Trait> traits = []>
    : ASLOp<mnemonic, traits # [Pure, SameOperandsAndResultType]> {
  let arguments = (ins type:$input);
  let results = (outs type:$result);
  let assemblyFormat = "$input attr-dict `:` type($result)";
  let hasFolder = 1;
}

// Pure comparison op: both operands same type, result is i1.
class ASL_CompareOp<string mnemonic, Type type, list<Trait> traits = []>
    : ASLOp<mnemonic, traits # [Pure, SameTypeOperands]> {
  let arguments = (ins type:$lhs, type:$rhs);
  let results = (outs I1:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` type($lhs)";
  let hasFolder = 1;
}

//===----------------------------------------------------------------------===//
// Integer arithmetic base classes
//===----------------------------------------------------------------------===//

class ASL_IntBinaryOp<string mnemonic, list<Trait> traits = []>
    : ASL_SameTypeBinaryOp<mnemonic, ASL_IntType, traits>;

class ASL_IntUnaryOp<string mnemonic, list<Trait> traits = []>
    : ASL_SameTypeUnaryOp<mnemonic, ASL_IntType, traits>;

class ASL_IntCompareOp<string mnemonic>
    : ASL_CompareOp<mnemonic, ASL_IntType>;

//===----------------------------------------------------------------------===//
// Bitvector base classes
//===----------------------------------------------------------------------===//

class ASL_BitsBinaryOp<string mnemonic, list<Trait> traits = []>
    : ASL_SameTypeBinaryOp<mnemonic, ASL_AnyBits, traits>;

class ASL_BitsUnaryOp<string mnemonic, list<Trait> traits = []>
    : ASL_SameTypeUnaryOp<mnemonic, ASL_AnyBits, traits>;

class ASL_BitsCompareOp<string mnemonic>
    : ASL_CompareOp<mnemonic, ASL_AnyBits>;

//===----------------------------------------------------------------------===//
// Real arithmetic base classes
//===----------------------------------------------------------------------===//

class ASL_RealBinaryOp<string mnemonic, list<Trait> traits = []>
    : ASL_SameTypeBinaryOp<mnemonic, ASL_RealType, traits>;

class ASL_RealUnaryOp<string mnemonic, list<Trait> traits = []>
    : ASL_SameTypeUnaryOp<mnemonic, ASL_RealType, traits>;

class ASL_RealCompareOp<string mnemonic>
    : ASL_CompareOp<mnemonic, ASL_RealType>;

//===----------------------------------------------------------------------===//
// Constants (5 ops)
//===----------------------------------------------------------------------===//

def ASL_IntConstantOp : ASLOp<"const.int", [Pure, ConstantLike]> {
  let summary = "Produce an arbitrary-precision integer constant";
  let arguments = (ins APIntAttr:$value);
  let results = (outs ASL_IntType:$result);
  let hasCustomAssemblyFormat = 1;
  let hasFolder = 1;
}

def ASL_StringConstantOp : ASLOp<"const.string", [Pure, ConstantLike]> {
  let summary = "Produce a string constant";
  let arguments = (ins StrAttr:$value);
  let results = (outs ASL_StringType:$result);
  let assemblyFormat = "$value attr-dict";
  let hasFolder = 1;
}

def ASL_RealConstantOp : ASLOp<"const.real", [Pure, ConstantLike]> {
  let summary = "Produce a rational constant";
  let description = [{
    Produces a constant rational value stored as an exact numerator/denominator
    pair in reduced form.

    Examples:
    ```
    %0 = asl.const.real 3 / 2      // rational 3/2
    %1 = asl.const.real 7           // integer 7 (denominator 1)
    %2 = asl.const.real -5 / 3     // negative rational
    ```
  }];
  let arguments = (ins ASL_RationalAttr:$value);
  let results = (outs ASL_RealType:$result);
  let hasCustomAssemblyFormat = 1;
  let hasFolder = 1;
}

def ASL_EnumConstantOp : ASLOp<"enum_constant", [Pure, ConstantLike]> {
  let summary = "Produce an enumeration constant";
  let arguments = (ins StrAttr:$value);
  let results = (outs ASL_AnyEnum:$result);
  let assemblyFormat = "$value attr-dict `:` type($result)";
  let hasFolder = 1;
}

//===----------------------------------------------------------------------===//
// Integer arithmetic (10 ops)
//===----------------------------------------------------------------------===//

def ASL_AddIntOp  : ASL_IntBinaryOp<"add_int",  [Commutative]>;
def ASL_SubIntOp  : ASL_IntBinaryOp<"sub_int">;
def ASL_MulIntOp  : ASL_IntBinaryOp<"mul_int",  [Commutative]>;
def ASL_DivIntOp  : ASL_IntBinaryOp<"div_int">  { let summary = "exact integer division"; }
def ASL_FDivIntOp : ASL_IntBinaryOp<"fdiv_int"> { let summary = "flooring integer division"; }
def ASL_FRemIntOp : ASL_IntBinaryOp<"frem_int"> { let summary = "flooring integer remainder"; }
def ASL_ExpIntOp  : ASL_IntBinaryOp<"exp_int">  { let summary = "integer exponentiation"; }
def ASL_NegIntOp  : ASL_IntUnaryOp<"neg_int">;
def ASL_ShlIntOp  : ASL_IntBinaryOp<"shl_int">  { let summary = "integer left shift (a * 2^b)"; }
def ASL_ShrIntOp  : ASL_IntBinaryOp<"shr_int">  { let summary = "integer right shift (fdiv(a, 2^b))"; }

//===----------------------------------------------------------------------===//
// Integer comparisons (6 ops)
//===----------------------------------------------------------------------===//

def ASL_EqIntOp : ASL_IntCompareOp<"eq_int">;
def ASL_NeIntOp : ASL_IntCompareOp<"ne_int">;
def ASL_LtIntOp : ASL_IntCompareOp<"lt_int">;
def ASL_LeIntOp : ASL_IntCompareOp<"le_int">;
def ASL_GtIntOp : ASL_IntCompareOp<"gt_int">;
def ASL_GeIntOp : ASL_IntCompareOp<"ge_int">;

//===----------------------------------------------------------------------===//
// Bitvector arithmetic (6 ops)
//===----------------------------------------------------------------------===//

def ASL_AddBitsOp : ASL_BitsBinaryOp<"add_bits", [Commutative]>;
def ASL_SubBitsOp : ASL_BitsBinaryOp<"sub_bits">;
def ASL_AndBitsOp : ASL_BitsBinaryOp<"and_bits", [Commutative]>;
def ASL_OrBitsOp  : ASL_BitsBinaryOp<"or_bits",  [Commutative]>;
def ASL_XorBitsOp : ASL_BitsBinaryOp<"xor_bits", [Commutative]>;
def ASL_NotBitsOp : ASL_BitsUnaryOp<"not_bits">;

//===----------------------------------------------------------------------===//
// Mixed bitvector-integer arithmetic (2 ops)
//===----------------------------------------------------------------------===//

class ASL_BitsIntBinaryOp<string mnemonic> : ASLOp<mnemonic, [Pure,
    TypesMatchWith<"result type matches bitvector operand",
                   "bv", "result", "$_self">
]> {
  let arguments = (ins ASL_AnyBits:$bv, ASL_IntType:$integer);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat =
    "$bv `,` $integer attr-dict `:` type($bv) `,` type($integer) `->` type($result)";
}

def ASL_AddBitsIntOp : ASL_BitsIntBinaryOp<"add_bits_int"> {
  let summary = "Add integer to bitvector";
  let hasFolder = 1;
}

def ASL_SubBitsIntOp : ASL_BitsIntBinaryOp<"sub_bits_int"> {
  let summary = "Subtract integer from bitvector";
}

//===----------------------------------------------------------------------===//
// Bitvector comparisons (2 ops)
//===----------------------------------------------------------------------===//

def ASL_EqBitsOp : ASL_BitsCompareOp<"eq_bits">;
def ASL_NeBitsOp : ASL_BitsCompareOp<"ne_bits">;

//===----------------------------------------------------------------------===//
// Bitvector shifts (4 ops)
// Bitvector input, integer shift amount, bitvector result.
//===----------------------------------------------------------------------===//

class ASL_BitsShiftOp<string mnemonic> : ASLOp<mnemonic, [Pure,
    TypesMatchWith<"result type matches input bitvector",
                   "input", "result", "$_self">
]> {
  let arguments = (ins ASL_AnyBits:$input, ASL_IntType:$shift);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat =
    "$input `,` $shift attr-dict `:` type($input) `,` type($shift) `->` type($result)";
}

def ASL_LSLOp : ASL_BitsShiftOp<"lsl"> { let summary = "logical shift left"; let hasFolder = 1; }
def ASL_LSROp : ASL_BitsShiftOp<"lsr"> { let summary = "logical shift right"; let hasFolder = 1; }
def ASL_ASROp : ASL_BitsShiftOp<"asr"> { let summary = "arithmetic shift right"; let hasFolder = 1; }
def ASL_ROROp : ASL_BitsShiftOp<"ror"> { let summary = "rotate right"; let hasFolder = 1; }

//===----------------------------------------------------------------------===//
// Slicing (7 ops)
//===----------------------------------------------------------------------===//

def ASL_SliceOp : ASLOp<"slice", [Pure]> {
  let summary = "Extract bits [hi:lo] from bitvector";
  let arguments = (ins ASL_AnyBits:$input, ASL_IntType:$hi, ASL_IntType:$lo);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat =
    "$input `,` $hi `,` $lo attr-dict `:` type($input) `->` type($result)";
}

def ASL_SliceWidthOp : ASLOp<"slice_width", [Pure]> {
  let summary = "Extract 'width' bits starting at 'lo'";
  let arguments = (ins ASL_AnyBits:$input, ASL_IntType:$lo, ASL_IntType:$width);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat =
    "$input `,` $lo `,` $width attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
  let hasCanonicalizer = 1;
}

def ASL_SliceElemOp : ASLOp<"slice_elem", [Pure]> {
  let summary = "Extract 'width' bits starting at lo*width";
  let arguments = (ins ASL_AnyBits:$input, ASL_IntType:$lo, ASL_IntType:$width);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat =
    "$input `,` $lo `,` $width attr-dict `:` type($input) `->` type($result)";
}

def ASL_SetSliceOp : ASLOp<"set_slice", [Pure,
    TypesMatchWith<"result type matches input", "input", "result", "$_self">
]> {
  let summary = "Set bits [hi:lo] in bitvector";
  let arguments = (ins
    ASL_AnyBits:$input, ASL_IntType:$hi, ASL_IntType:$lo,
    ASL_AnyBits:$value
  );
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat =
    "$input `,` $hi `,` $lo `,` $value attr-dict `:` "
    "type($input) `,` type($value) `->` type($result)";
}

def ASL_SetSliceWidthOp : ASLOp<"set_slice_width", [Pure,
    TypesMatchWith<"result type matches input", "input", "result", "$_self">
]> {
  let summary = "Set 'width' bits starting at 'lo'";
  let arguments = (ins
    ASL_AnyBits:$input, ASL_IntType:$lo, ASL_IntType:$width,
    ASL_AnyBits:$value
  );
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat =
    "$input `,` $lo `,` $width `,` $value attr-dict `:` "
    "type($input) `,` type($value) `->` type($result)";
}

def ASL_GetBitOp : ASLOp<"get_bit", [Pure]> {
  let summary = "Extract single bit from bitvector";
  let arguments = (ins ASL_AnyBits:$input, ASL_IntType:$index);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat =
    "$input `,` $index attr-dict `:` type($input) `->` type($result)";
}

def ASL_SetBitOp : ASLOp<"set_bit", [Pure,
    TypesMatchWith<"result type matches input", "input", "result", "$_self">
]> {
  let summary = "Set single bit in bitvector";
  let arguments = (ins ASL_AnyBits:$input, ASL_IntType:$index, ASL_AnyBits:$value);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat =
    "$input `,` $index `,` $value attr-dict `:` "
    "type($input) `,` type($value) `->` type($result)";
  let hasVerifier = 1;
}

//===----------------------------------------------------------------------===//
// Concatenation and replication (4 ops)
//===----------------------------------------------------------------------===//

def ASL_ConcatOp : ASLOp<"concat", [Pure]> {
  let summary = "Concatenate two bitvectors";
  let arguments = (ins ASL_AnyBits:$hi, ASL_AnyBits:$lo);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat =
    "$hi `,` $lo attr-dict `:` type($hi) `,` type($lo) `->` type($result)";
  let hasVerifier = 1;
  let hasFolder = 1;
  let hasCanonicalizer = 1;
}

def ASL_ReplicateOp : ASLOp<"replicate", [Pure]> {
  let summary = "Replicate bitvector N times";
  let arguments = (ins ASL_AnyBits:$input, ASL_IntType:$count);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat =
    "$input `,` $count attr-dict `:` type($input) `,` type($count) `->` type($result)";
  let hasFolder = 1;
}

def ASL_ZerosOp : ASLOp<"zeros", [Pure]> {
  let summary = "Create zero bitvector of given width";
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat = "attr-dict `:` type($result)";
}

def ASL_OnesOp : ASLOp<"ones", [Pure]> {
  let summary = "Create all-ones bitvector of given width";
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat = "attr-dict `:` type($result)";
}

//===----------------------------------------------------------------------===//
// Conversions (6 ops)
//===----------------------------------------------------------------------===//

def ASL_CvtBitsUIntOp : ASLOp<"cvt_bits_uint", [Pure]> {
  let summary = "Convert bitvector to unsigned integer";
  let arguments = (ins ASL_AnyBits:$input);
  let results = (outs ASL_IntType:$result);
  let assemblyFormat = "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def ASL_CvtBitsSIntOp : ASLOp<"cvt_bits_sint", [Pure]> {
  let summary = "Convert bitvector to signed integer";
  let arguments = (ins ASL_AnyBits:$input);
  let results = (outs ASL_IntType:$result);
  let assemblyFormat = "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def ASL_CvtIntBitsOp : ASLOp<"cvt_int_bits", [Pure]> {
  let summary = "Convert integer to bitvector (truncating)";
  let arguments = (ins ASL_IntType:$input);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat = "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def ASL_ZeroExtendOp : ASLOp<"zero_extend", [Pure]> {
  let summary = "Zero-extend bitvector to wider width";
  let arguments = (ins ASL_AnyBits:$input);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat = "$input attr-dict `:` type($input) `->` type($result)";
  let hasVerifier = 1;
  let hasFolder = 1;
}

def ASL_SignExtendOp : ASLOp<"sign_extend", [Pure]> {
  let summary = "Sign-extend bitvector to wider width";
  let arguments = (ins ASL_AnyBits:$input);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat = "$input attr-dict `:` type($input) `->` type($result)";
  let hasVerifier = 1;
  let hasFolder = 1;
}

def ASL_TruncateOp : ASLOp<"truncate", [Pure]> {
  let summary = "Truncate bitvector to narrower width";
  let arguments = (ins ASL_AnyBits:$input);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat = "$input attr-dict `:` type($input) `->` type($result)";
  let hasVerifier = 1;
}

//===----------------------------------------------------------------------===//
// Dynamic-width bitvector ops
//===----------------------------------------------------------------------===//

// Use ASL_DynBitsType directly — it's a singleton type and is buildable.

def ASL_ZerosDynOp : ASLOp<"zeros.dyn", [Pure]> {
  let summary = "Create zero bitvector with runtime width";
  let arguments = (ins ASL_IntType:$width);
  let results = (outs ASL_DynBitsType:$result);
  let assemblyFormat = "$width attr-dict";
}

def ASL_OnesDynOp : ASLOp<"ones.dyn", [Pure]> {
  let summary = "Create all-ones bitvector with runtime width";
  let arguments = (ins ASL_IntType:$width);
  let results = (outs ASL_DynBitsType:$result);
  let assemblyFormat = "$width attr-dict";
}

def ASL_ZeroExtendDynOp : ASLOp<"zero_extend.dyn", [Pure]> {
  let summary = "Zero-extend bitvector to runtime width";
  let arguments = (ins ASL_AnyBits:$input, ASL_IntType:$width);
  let results = (outs ASL_DynBitsType:$result);
  let assemblyFormat =
    "$input `,` $width attr-dict `:` type($input)";
}

def ASL_SignExtendDynOp : ASLOp<"sign_extend.dyn", [Pure]> {
  let summary = "Sign-extend bitvector to runtime width";
  let arguments = (ins ASL_AnyBits:$input, ASL_IntType:$width);
  let results = (outs ASL_DynBitsType:$result);
  let assemblyFormat =
    "$input `,` $width attr-dict `:` type($input)";
}

def ASL_ReplicateDynOp : ASLOp<"replicate.dyn", [Pure]> {
  let summary = "Replicate bitvector to runtime width";
  let arguments = (ins ASL_AnyBits:$input, ASL_IntType:$width);
  let results = (outs ASL_DynBitsType:$result);
  let assemblyFormat =
    "$input `,` $width attr-dict `:` type($input)";
}

def ASL_SliceDynOp : ASLOp<"slice.dyn", [Pure]> {
  let summary = "Extract a runtime-width slice from a bitvector";
  let arguments = (ins ASL_AnyBits:$input, ASL_IntType:$lo, ASL_IntType:$width);
  let results = (outs ASL_DynBitsType:$result);
  let assemblyFormat =
    "$input `,` $lo `,` $width attr-dict `:` type($input)";
}

def ASL_CvtIntBitsDynOp : ASLOp<"cvt_int_bits.dyn", [Pure]> {
  let summary = "Convert integer to dynamic-width bitvector";
  let arguments = (ins ASL_IntType:$input, ASL_IntType:$width);
  let results = (outs ASL_DynBitsType:$result);
  let assemblyFormat = "$input `,` $width attr-dict";
}

def ASL_BitsWidthOp : ASLOp<"bits.width", [Pure]> {
  let summary = "Get the runtime width of a dynamic bitvector";
  let arguments = (ins ASL_DynBitsType:$input);
  let results = (outs ASL_IntType:$result);
  let assemblyFormat = "$input attr-dict";
}

def ASL_BitsToDynOp : ASLOp<"bits.to_dyn", [Pure]> {
  let summary = "Convert static-width bitvector to dynamic";
  let arguments = (ins ASL_AnyBits:$input);
  let results = (outs ASL_DynBitsType:$result);
  let assemblyFormat = "$input attr-dict `:` type($input)";
}

def ASL_BitsFromDynOp : ASLOp<"bits.from_dyn", [Pure]> {
  let summary = "Convert dynamic bitvector to static width (asserts match)";
  let arguments = (ins ASL_DynBitsType:$input);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat = "$input attr-dict `:` type($input) `->` type($result)";
}

//===----------------------------------------------------------------------===//
// Real arithmetic (8 ops)
//===----------------------------------------------------------------------===//

def ASL_AddRealOp : ASL_RealBinaryOp<"add_real", [Commutative]>;
def ASL_SubRealOp : ASL_RealBinaryOp<"sub_real">;
def ASL_MulRealOp : ASL_RealBinaryOp<"mul_real", [Commutative]>;
def ASL_DivRealOp : ASL_RealBinaryOp<"div_real"> {
  let summary = "exact rational division";
}
def ASL_NegRealOp : ASL_RealUnaryOp<"neg_real">;

def ASL_ExpRealOp : ASLOp<"exp_real", [Pure]> {
  let summary = "real exponentiation (a^b, b is integer)";
  let arguments = (ins ASL_RealType:$base, ASL_IntType:$exponent);
  let results = (outs ASL_RealType:$result);
  let assemblyFormat =
    "$base `,` $exponent attr-dict `:` type($base) `,` type($exponent)";
}

def ASL_MulIntRealOp : ASLOp<"mul_int_real", [Pure]> {
  let summary = "multiply integer by real";
  let arguments = (ins ASL_IntType:$integer, ASL_RealType:$real);
  let results = (outs ASL_RealType:$result);
  let assemblyFormat =
    "$integer `,` $real attr-dict `:` type($integer) `,` type($real)";
}

def ASL_MulRealIntOp : ASLOp<"mul_real_int", [Pure]> {
  let summary = "multiply real by integer";
  let arguments = (ins ASL_RealType:$real, ASL_IntType:$integer);
  let results = (outs ASL_RealType:$result);
  let assemblyFormat =
    "$real `,` $integer attr-dict `:` type($real) `,` type($integer)";
}

//===----------------------------------------------------------------------===//
// Real conversions and misc (5 ops)
//===----------------------------------------------------------------------===//

def ASL_CvtIntRealOp : ASLOp<"cvt_int_real", [Pure]> {
  let summary = "Convert integer to real";
  let arguments = (ins ASL_IntType:$input);
  let results = (outs ASL_RealType:$result);
  let assemblyFormat = "$input attr-dict `:` type($input) `->` type($result)";
}

def ASL_RoundDownOp : ASLOp<"round_down", [Pure]> {
  let summary = "Round real to integer (floor)";
  let arguments = (ins ASL_RealType:$input);
  let results = (outs ASL_IntType:$result);
  let assemblyFormat = "$input attr-dict `:` type($input) `->` type($result)";
}

def ASL_RoundUpOp : ASLOp<"round_up", [Pure]> {
  let summary = "Round real to integer (ceiling)";
  let arguments = (ins ASL_RealType:$input);
  let results = (outs ASL_IntType:$result);
  let assemblyFormat = "$input attr-dict `:` type($input) `->` type($result)";
}

def ASL_AbsRealOp : ASL_RealUnaryOp<"abs_real"> {
  let summary = "absolute value of real";
}

def ASL_SqrtRealOp : ASLOp<"sqrt_real", [Pure]> {
  let summary = "Square root of real (rounded to given precision)";
  let arguments = (ins ASL_RealType:$input, ASL_IntType:$precision);
  let results = (outs ASL_RealType:$result);
  let assemblyFormat =
    "$input `,` $precision attr-dict `:` type($input) `,` type($precision)";
}

//===----------------------------------------------------------------------===//
// Real comparisons (6 ops)
//===----------------------------------------------------------------------===//

def ASL_EqRealOp : ASL_RealCompareOp<"eq_real">;
def ASL_NeRealOp : ASL_RealCompareOp<"ne_real">;
def ASL_LtRealOp : ASL_RealCompareOp<"lt_real">;
def ASL_LeRealOp : ASL_RealCompareOp<"le_real">;
def ASL_GtRealOp : ASL_RealCompareOp<"gt_real">;
def ASL_GeRealOp : ASL_RealCompareOp<"ge_real">;

//===----------------------------------------------------------------------===//
// Enum comparisons (2 ops)
//===----------------------------------------------------------------------===//

def ASL_EqEnumOp : ASL_CompareOp<"eq_enum", ASL_AnyEnum>;
def ASL_NeEnumOp : ASL_CompareOp<"ne_enum", ASL_AnyEnum>;

//===----------------------------------------------------------------------===//
// String operations (4 ops)
//===----------------------------------------------------------------------===//

def ASL_EqStringOp  : ASL_CompareOp<"eq_string", ASL_StringType>;
def ASL_NeStringOp  : ASL_CompareOp<"ne_string", ASL_StringType>;

def ASL_ConcatStringOp : ASL_SameTypeBinaryOp<"concat_string", ASL_StringType> {
  let summary = "concatenate two strings";
}

def ASL_ToStringOp : ASLOp<"to_string", [Pure]> {
  let summary = "Convert value to string representation";
  let arguments = (ins AnyType:$input);
  let results = (outs ASL_StringType:$result);
  let assemblyFormat = "$input attr-dict `:` type($input) `->` type($result)";
}

//===----------------------------------------------------------------------===//
// Array operations (5 ops)
//===----------------------------------------------------------------------===//

def ASL_ArrayCreateOp : ASLOp<"array_create", [Pure]> {
  let summary = "Create an array with all elements set to a value";
  let arguments = (ins ASL_IntType:$length, AnyType:$value);
  let results = (outs ASL_AnyArray:$result);
  let assemblyFormat =
    "$length `,` $value attr-dict `:` type($value) `->` type($result)";
}

def ASL_ArrayGetOp : ASLOp<"array_get", [Pure]> {
  let summary = "Read array element by integer index";
  let arguments = (ins ASL_AnyArray:$array, ASL_IntType:$index);
  let results = (outs AnyType:$result);
  let assemblyFormat =
    "$array `,` $index attr-dict `:` type($array) `,` type($index) `->` type($result)";
}

def ASL_ArraySetOp : ASLOp<"array_set", [Pure,
    TypesMatchWith<"result type matches array operand",
                   "array", "result", "$_self">
]> {
  let summary = "Update array element by integer index (returns new array)";
  let arguments = (ins ASL_AnyArray:$array, ASL_IntType:$index, AnyType:$value);
  let results = (outs ASL_AnyArray:$result);
  let assemblyFormat =
    "$array `,` $index `,` $value attr-dict `:` "
    "type($array) `,` type($index) `,` type($value) `->` type($result)";
  let hasVerifier = 1;
}

def ASL_EnumArrayGetOp : ASLOp<"enum_array_get", [Pure]> {
  let summary = "Read enum-indexed array element";
  let arguments = (ins ASL_AnyEnumArray:$array, ASL_AnyEnum:$label);
  let results = (outs AnyType:$result);
  let assemblyFormat =
    "$array `,` $label attr-dict `:` type($array) `,` type($label) `->` type($result)";
}

def ASL_EnumArraySetOp : ASLOp<"enum_array_set", [Pure,
    TypesMatchWith<"result type matches array operand",
                   "array", "result", "$_self">
]> {
  let summary = "Update enum-indexed array element (returns new array)";
  let arguments = (ins ASL_AnyEnumArray:$array, ASL_AnyEnum:$label, AnyType:$value);
  let results = (outs ASL_AnyEnumArray:$result);
  let assemblyFormat =
    "$array `,` $label `,` $value attr-dict `:` "
    "type($array) `,` type($label) `,` type($value) `->` type($result)";
  let hasVerifier = 1;
}

//===----------------------------------------------------------------------===//
// Control flow (5 ops)
//===----------------------------------------------------------------------===//

def ASL_YieldOp : ASLOp<"yield", [Pure, ReturnLike, Terminator]> {
  let summary = "Yield values from a region";
  let description = [{
    Terminates a region and yields values to the parent operation.
    Used as the normal exit from case/try regions.
  }];
  let arguments = (ins Variadic<AnyType>:$values);
  let assemblyFormat = "($values^ `:` type($values))? attr-dict";
}

def ASL_CaseOp : ASLOp<"case", [RecursiveMemoryEffects]> {
  let summary = "Structured multi-way branch (case/switch)";
  let description = [{
    Multi-way branch on a scrutinee value. The body region contains
    `asl.when` and optionally `asl.otherwise` operations.
  }];
  let arguments = (ins AnyType:$scrutinee);
  let results = (outs Variadic<AnyType>:$results);
  let regions = (region SizedRegion<1>:$body);
  let hasCustomAssemblyFormat = 1;
  let hasVerifier = 1;
}

def ASL_WhenOp : ASLOp<"when", [HasParent<"CaseOp">,
                                  RecursiveMemoryEffects]> {
  let summary = "Case arm with pattern match";
  let description = [{
    A single arm of an `asl.case` operation. Carries pattern attributes
    for matching. The body terminates with `asl.yield`.
  }];
  let arguments = (ins ArrayAttr:$patterns);
  let regions = (region SizedRegion<1>:$body);
  let hasCustomAssemblyFormat = 1;
}

def ASL_OtherwiseOp : ASLOp<"otherwise", [HasParent<"CaseOp">,
                                            RecursiveMemoryEffects]> {
  let summary = "Default case arm";
  let regions = (region SizedRegion<1>:$body);
  let assemblyFormat = "$body attr-dict";
}

def ASL_GuardOp : ASLOp<"guard", [HasParent<"WhenOp">]> {
  let summary = "Guard condition in a when arm";
  let description = [{
    If the guard condition is false, fall through to the next arm.
  }];
  let arguments = (ins I1:$condition);
  let assemblyFormat = "$condition attr-dict";
}

//===----------------------------------------------------------------------===//
// State access (6 ops)
//===----------------------------------------------------------------------===//

def ASL_ReadRegOp : ASLOp<"read_reg", [MemoryEffects<[MemRead]>]> {
  let summary = "Read an architectural register";
  let arguments = (ins
    StrAttr:$reg_name,
    Variadic<AnyType>:$indices
  );
  let results = (outs AnyType:$result);
  let assemblyFormat = [{
    $reg_name `(` $indices `)` attr-dict `:` functional-type($indices, $result)
  }];
}

def ASL_WriteRegOp : ASLOp<"write_reg", [MemoryEffects<[MemWrite]>]> {
  let summary = "Write an architectural register";
  let arguments = (ins
    StrAttr:$reg_name,
    Variadic<AnyType>:$indices,
    AnyType:$value
  );
  let hasCustomAssemblyFormat = 1;
}

def ASL_ReadMemOp : ASLOp<"read_mem", [MemoryEffects<[MemRead]>]> {
  let summary = "Read from memory";
  let arguments = (ins ASL_AnyBits:$address, ASL_IntType:$size);
  let results = (outs ASL_AnyBits:$result);
  let assemblyFormat = [{
    $address `,` $size attr-dict `:` type($address) `,` type($size) `->` type($result)
  }];
}

def ASL_WriteMemOp : ASLOp<"write_mem", [MemoryEffects<[MemWrite]>]> {
  let summary = "Write to memory";
  let arguments = (ins
    ASL_AnyBits:$address, ASL_IntType:$size, ASL_AnyBits:$value
  );
  let assemblyFormat = [{
    $address `,` $size `,` $value attr-dict `:`
    type($address) `,` type($size) `,` type($value)
  }];
}

def ASL_GlobalOp : ASLOp<"global", [Symbol, IsolatedFromAbove]> {
  let summary = "Declare a global variable";
  let description = [{
    Declares a global variable with a name, type, and optional initializer
    region. The region, if present, contains ops that compute the initial
    value and terminate with `asl.yield`. If the region is absent, the
    initial value is UNKNOWN (arbitrary).

    ```mlir
    asl.global "x" : i32 {
      %c = arith.constant 42 : i32
      asl.yield %c : i32
    }
    asl.global "y" : i64   // no initializer, value is UNKNOWN
    ```
  }];
  let arguments = (ins
    SymbolNameAttr:$sym_name,
    TypeAttr:$type
  );
  let regions = (region MaxSizedRegion<1>:$initializer);
  let hasCustomAssemblyFormat = 1;
}

def ASL_GlobalYieldOp : ASLOp<"global.yield", [Pure, ReturnLike, Terminator]> {
  let summary = "Yield a value from a global initializer region";
  let arguments = (ins AnyType:$value);
  let assemblyFormat = "$value attr-dict `:` type($value)";
}

def ASL_ReadGlobalOp : ASLOp<"read_global", [MemoryEffects<[MemRead]>]> {
  let summary = "Read a global variable";
  let arguments = (ins FlatSymbolRefAttr:$global_name);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$global_name attr-dict `:` type($result)";
}

def ASL_WriteGlobalOp : ASLOp<"write_global", [MemoryEffects<[MemWrite]>]> {
  let summary = "Write a global variable";
  let arguments = (ins FlatSymbolRefAttr:$global_name, AnyType:$value);
  let assemblyFormat = "$global_name `,` $value attr-dict `:` type($value)";
}

//===----------------------------------------------------------------------===//
// Local variables (3 ops)
//===----------------------------------------------------------------------===//

def ASL_AllocLocalOp : ASLOp<"local", [
    DeclareOpInterfaceMethods<PromotableAllocationOpInterface>
]> {
  let summary = "Allocate a mutable local variable slot";
  let description = [{
    Allocates a mutable local variable. Returns a reference that can be
    read with `asl.local.read` and written with `asl.local.write`.
    Promoted to SSA values by the mem2reg pass.
  }];
  let results = (outs ASL_AnyRef:$result);
  let assemblyFormat = "attr-dict `:` type($result)";
}

def ASL_ReadLocalOp : ASLOp<"local.read", [
    DeclareOpInterfaceMethods<PromotableMemOpInterface>
]> {
  let summary = "Read from a local variable slot";
  let arguments = (ins ASL_AnyRef:$ref);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$ref attr-dict `:` type($ref) `->` type($result)";
}

def ASL_WriteLocalOp : ASLOp<"local.write", [
    DeclareOpInterfaceMethods<PromotableMemOpInterface>
]> {
  let summary = "Write to a local variable slot";
  let arguments = (ins ASL_AnyRef:$ref, AnyType:$value);
  let assemblyFormat = "$ref `,` $value attr-dict `:` type($ref) `,` type($value)";
}

//===----------------------------------------------------------------------===//
// Records (3 ops)
//===----------------------------------------------------------------------===//

def ASL_RecordCreateOp : ASLOp<"record", [Pure]> {
  let summary = "Construct a record value";
  let arguments = (ins
    StrAttr:$record_name,
    Variadic<AnyType>:$fields
  );
  let results = (outs ASL_AnyRecord:$result);
  let hasCustomAssemblyFormat = 1;
  let hasVerifier = 1;
}

def ASL_GetFieldOp : ASLOp<"get_field", [Pure]> {
  let summary = "Extract a field from a record";
  let arguments = (ins StrAttr:$field_name, ASL_AnyRecord:$record);
  let results = (outs AnyType:$result);
  let assemblyFormat =
    "$field_name $record attr-dict `:` type($record) `->` type($result)";
}

def ASL_SetFieldOp : ASLOp<"set_field", [Pure,
    TypesMatchWith<"result type matches record operand",
                   "record", "result", "$_self">
]> {
  let summary = "Update a field in a record (returns new record)";
  let arguments = (ins
    StrAttr:$field_name, ASL_AnyRecord:$record, AnyType:$value
  );
  let results = (outs ASL_AnyRecord:$result);
  let assemblyFormat =
    "$field_name $record `,` $value attr-dict `:` "
    "type($record) `,` type($value) `->` type($result)";
}

//===----------------------------------------------------------------------===//
// Tuples (2 ops)
//===----------------------------------------------------------------------===//

def ASL_TupleCreateOp : ASLOp<"tuple", [Pure]> {
  let summary = "Construct a tuple from values";
  let arguments = (ins Variadic<AnyType>:$elements);
  let results = (outs ASL_AnyType:$result);
  let assemblyFormat =
    "`(` $elements `)` attr-dict `:` functional-type($elements, $result)";
  let hasFolder = 1;
}

def ASL_TupleGetOp : ASLOp<"tuple.get", [Pure]> {
  let summary = "Extract an element from a tuple by index";
  let arguments = (ins ASL_AnyType:$tuple, I64Attr:$index);
  let results = (outs AnyType:$result);
  let assemblyFormat =
    "$tuple `[` $index `]` attr-dict `:` type($tuple) `->` type($result)";
  let hasFolder = 1;
}

//===----------------------------------------------------------------------===//
// Miscellaneous (4 ops)
//===----------------------------------------------------------------------===//

def ASL_AssertOp : ASLOp<"assert", []> {
  let summary = "Runtime assertion";
  let arguments = (ins I1:$condition, StrAttr:$message);
  let assemblyFormat = "$condition `,` $message attr-dict";
}

def ASL_UnreachableOp : ASLOp<"unreachable", [Terminator]> {
  let summary = "Mark unreachable code";
  let assemblyFormat = "attr-dict";
}

def ASL_PrintOp : ASLOp<"print", []> {
  let summary = "Print values (debugging)";
  let arguments = (ins Variadic<AnyType>:$values);
  let assemblyFormat = "attr-dict (`(` $values^ `)` `:` type($values))?";
}

def ASL_ArbitraryOp : ASLOp<"arbitrary", []> {
  let summary = "Produce an implementation-defined value";
  let results = (outs AnyType:$result);
  let assemblyFormat = "attr-dict `:` type($result)";
}

//===----------------------------------------------------------------------===//
// Exception handling (3 ops)
//===----------------------------------------------------------------------===//

def ASL_TryOp : ASLOp<"try", [RecursiveMemoryEffects]> {
  let summary = "Structured exception handling";
  let description = [{
    Try/catch block. The first region is the try body. Subsequent regions
    are catch handlers, each with a block argument for the caught exception.
    An optional otherwise region catches any unmatched exception.
  }];
  let results = (outs Variadic<AnyType>:$results);
  let regions = (region SizedRegion<1>:$tryBody,
                        VariadicRegion<SizedRegion<1>>:$catchRegions);
  let hasCustomAssemblyFormat = 1;
  let hasVerifier = 1;
}

def ASL_ExceptionOp : ASLOp<"exception", [Pure]> {
  let summary = "Construct an exception value";
  let arguments = (ins
    StrAttr:$exception_name,
    Variadic<AnyType>:$fields
  );
  let results = (outs ASL_AnyException:$result);
  let hasCustomAssemblyFormat = 1;
}

def ASL_ThrowOp : ASLOp<"throw", [Terminator]> {
  let summary = "Throw an exception";
  let arguments = (ins ASL_AnyException:$exception);
  let assemblyFormat = "$exception attr-dict `:` type($exception)";
}

//===----------------------------------------------------------------------===//
// Type assertion (1 op)
//===----------------------------------------------------------------------===//

def ASL_AssertTypeOp : ASLOp<"assert_type", []> {
  let summary = "Runtime-checked type narrowing";
  let description = [{
    ASL's `expr as ty` -- runtime-checked type narrowing. Throws a dynamic
    error if the value doesn't satisfy the constraint.
  }];
  let arguments = (ins AnyType:$input, OptionalAttr<AnyAttr>:$constraint);
  let results = (outs AnyType:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
}

#endif // ASLKIT_DIALECT_ASL_ASLOPS
