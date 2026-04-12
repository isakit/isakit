#ifndef SLKIT_DIALECT_DYN_DYNOPS_TD
#define SLKIT_DIALECT_DYN_DYNOPS_TD

include "slkit/Dialect/Dyn/DynDialect.td"
include "slkit/Dialect/Dyn/DynTypes.td"
include "slkit/Dialect/Dyn/DynAttributes.td"
include "slkit/Dialect/AP/APTypes.td"
include "mlir/Interfaces/SideEffectInterfaces.td"

def SameOperandsAndResultType
    : NativeOpTrait<"SameOperandsAndResultType">;

// Construction and Query

def Dyn_ConstantOp : DynOp<"constant", [ConstantLike, Pure]> {
  let summary = "Constant bitvector from bit array";
  let description = [{
    Create a constant bitvector from a bit array attribute.

    Example:
    ```mlir
    %0 = dyn.constant dense<[1, 0, 1, 1]> : !dyn.bits
    ```
  }];

  let arguments = (ins APIntAttr:$value);
  let results = (outs DynBitsLike:$result);

  let hasCustomAssemblyFormat = 1;
  let hasFolder = 1;
}

def Dyn_ZerosOp : DynOp<"zeros", [Pure]> {
  let summary = "All-zero bitvector of given width";
  let arguments = (ins Index:$width);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat = "$width attr-dict `:` type($result)";
}

def Dyn_OnesOp : DynOp<"ones", [Pure]> {
  let summary = "All-one bitvector of given width";
  let arguments = (ins Index:$width);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat = "$width attr-dict `:` type($result)";
}

def Dyn_WidthOp : DynOp<"width", [Pure]> {
  let summary = "Runtime width of a bitvector";
  let arguments = (ins DynBitsLike:$bv);
  let results = (outs Index:$result);
  let assemblyFormat = "$bv attr-dict `:` type($result)";
}

// Arithmetic

class Dyn_VariadicOp<string mnemonic, list<Trait> traits = []>
    : DynOp<mnemonic, traits # [Pure, Commutative,
                                  SameOperandsAndResultType]> {
  let arguments = (ins Variadic<DynBitsLike>:$inputs);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat = "$inputs attr-dict `:` type($result)";
}

class Dyn_BinaryOp<string mnemonic, list<Trait> traits = []>
    : DynOp<mnemonic, traits # [Pure, SameOperandsAndResultType]> {
  let arguments = (ins DynBitsLike:$lhs, DynBitsLike:$rhs);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` type($result)";
}

def Dyn_AddOp  : Dyn_VariadicOp<"add"> {
  let summary = "Modular addition";
}
def Dyn_MulOp  : Dyn_VariadicOp<"mul"> {
  let summary = "Modular multiplication";
}
def Dyn_SubOp  : Dyn_BinaryOp<"sub"> {
  let summary = "Modular subtraction";
}
def Dyn_DivUOp : Dyn_BinaryOp<"divu"> {
  let summary = "Unsigned division";
}
def Dyn_DivSOp : Dyn_BinaryOp<"divs"> {
  let summary = "Signed division";
}
def Dyn_ModUOp : Dyn_BinaryOp<"modu"> {
  let summary = "Unsigned modulo";
}
def Dyn_ModSOp : Dyn_BinaryOp<"mods"> {
  let summary = "Signed modulo";
}

// Bitwise

def Dyn_AndOp : Dyn_VariadicOp<"and"> {
  let summary = "Bitwise AND";
}
def Dyn_OrOp  : Dyn_VariadicOp<"or"> {
  let summary = "Bitwise OR";
}
def Dyn_XorOp : Dyn_VariadicOp<"xor"> {
  let summary = "Bitwise XOR";
}

def Dyn_NotOp : DynOp<"not", [Pure, SameOperandsAndResultType]> {
  let summary = "Bitwise complement";
  let arguments = (ins DynBitsLike:$input);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat = "$input attr-dict `:` type($result)";
}

// Shifts

class Dyn_ShiftOp<string mnemonic, list<Trait> traits = []>
    : DynOp<mnemonic, traits # [Pure]> {
  let arguments = (ins DynBitsLike:$bv, Index:$amount);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat = "$bv `,` $amount attr-dict `:` type($result)";
}

def Dyn_ShlOp  : Dyn_ShiftOp<"shl"> {
  let summary = "Shift left";
}
def Dyn_LShrOp : Dyn_ShiftOp<"lshr"> {
  let summary = "Logical shift right";
}
def Dyn_AShrOp : Dyn_ShiftOp<"ashr"> {
  let summary = "Arithmetic shift right";
}

// Comparison

def Dyn_ICmpOp : DynOp<"icmp", [Pure, SameTypeOperands]> {
  let summary = "Integer comparison";
  let description = [{
    Compare two same-width bitvectors using the given predicate.
    Returns `i1`.

    Example:
    ```mlir
    %0 = dyn.icmp eq %a, %b : !dyn.bits
    ```
  }];

  let arguments = (ins ICmpPredicateAttr:$predicate,
                       DynBitsLike:$lhs, DynBitsLike:$rhs);
  let results = (outs I1:$result);
  let assemblyFormat =
    "$predicate $lhs `,` $rhs attr-dict `:` type($lhs)";
}

// Bit Manipulation

def Dyn_ExtractOp : DynOp<"extract", [Pure]> {
  let summary = "Extract a contiguous range of bits";
  let arguments = (ins DynBitsLike:$bv, Index:$offset, Index:$length);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat =
    "$bv `,` $offset `,` $length attr-dict `:` type($result)";
}

def Dyn_InjectOp : DynOp<"inject", [Pure]> {
  let summary = "Replace a contiguous range of bits";
  let arguments = (ins DynBitsLike:$bv, Index:$offset, DynBitsLike:$val);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat =
    "$bv `,` $offset `,` $val attr-dict `:` type($result)";
}

def Dyn_ConcatOp : DynOp<"concat", [Pure]> {
  let summary = "Concatenate bitvectors (MSB-first)";
  let description = [{
    Concatenate bitvectors. The result width is the sum of the input widths.
    Operands are ordered MSB-first (matching `comb.concat` convention).

    Example:
    ```mlir
    %0 = dyn.concat %hi, %lo : !dyn.bits
    ```
  }];
  let arguments = (ins Variadic<DynBitsLike>:$inputs);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat = "$inputs attr-dict `:` type($result)";
  let hasVerifier = 1;
}

def Dyn_ReplicateOp : DynOp<"replicate", [Pure]> {
  let summary = "Replicate a bitvector N times";
  let arguments = (ins DynBitsLike:$bv, Index:$count);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat = "$bv `,` $count attr-dict `:` type($result)";
}

def Dyn_ReverseOp : DynOp<"reverse", [Pure, SameOperandsAndResultType]> {
  let summary = "Reverse bit order";
  let arguments = (ins DynBitsLike:$bv);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat = "$bv attr-dict `:` type($result)";
}

def Dyn_ParityOp : DynOp<"parity", [Pure]> {
  let summary = "Bitwise parity (XOR reduction)";
  let arguments = (ins DynBitsLike:$bv);
  let results = (outs I1:$result);
  let assemblyFormat = "$bv attr-dict `:` type($result)";
}

// Size Changes

class Dyn_SizeChangeOp<string mnemonic, list<Trait> traits = []>
    : DynOp<mnemonic, traits # [Pure]> {
  let arguments = (ins DynBitsLike:$bv, Index:$width);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat = "$bv `,` $width attr-dict `:` type($result)";
}

def Dyn_ZextOp  : Dyn_SizeChangeOp<"zext"> {
  let summary = "Zero-extend to a wider width";
}
def Dyn_SextOp  : Dyn_SizeChangeOp<"sext"> {
  let summary = "Sign-extend to a wider width";
}
def Dyn_TruncOp : Dyn_SizeChangeOp<"trunc"> {
  let summary = "Truncate to a narrower width";
}

// Conversions

def Dyn_FromStaticOp : DynOp<"from_static", [Pure]> {
  let summary = "Convert static iN to dynamic bits";
  let arguments = (ins SignlessIntegerLike:$input);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def Dyn_ToStaticOp : DynOp<"to_static", [Pure]> {
  let summary = "Convert dynamic bits to static iN";
  let arguments = (ins DynBitsLike:$input);
  let results = (outs SignlessIntegerLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
  let hasFolder = 1;
}

def Dyn_FromIntOp : DynOp<"from_int", [Pure]> {
  let summary = "Convert arbitrary-precision integer to bitvector";
  let arguments = (ins APIntLike:$val, Index:$width);
  let results = (outs DynBitsLike:$result);
  let assemblyFormat =
    "$val `,` $width attr-dict `:`"
    " `(` type($val) `,` type($width) `)` `->` type($result)";
}

def Dyn_ToUintOp : DynOp<"to_uint", [Pure]> {
  let summary = "Interpret bitvector as unsigned AP integer";
  let arguments = (ins DynBitsLike:$input);
  let results = (outs APIntLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
}

def Dyn_ToSintOp : DynOp<"to_sint", [Pure]> {
  let summary = "Interpret bitvector as signed AP integer";
  let arguments = (ins DynBitsLike:$input);
  let results = (outs APIntLike:$result);
  let assemblyFormat =
    "$input attr-dict `:` type($input) `->` type($result)";
}

#endif // SLKIT_DIALECT_DYN_DYNOPS_TD
