#ifndef SLKIT_DIALECT_ASL_ASLEXPRESSIONS_TD
#define SLKIT_DIALECT_ASL_ASLEXPRESSIONS_TD

include "slkit/Dialect/ASL/ASLDialect.td"
include "slkit/Dialect/ASL/ASLTypes.td"
include "slkit/Dialect/ASL/ASLAttributes.td"
include "mlir/Interfaces/ControlFlowInterfaces.td"
include "mlir/Interfaces/InferTypeOpInterface.td"
include "mlir/Interfaces/SideEffectInterfaces.td"

// Helper classes for binary ops

class ASL_IntBinOp<string mnemonic, string desc>
    : ASL_ExprOp<"binop." # mnemonic, [SameOperandsAndResultType]> {
  let summary = desc;
  let arguments = (ins ASL_IntType:$lhs, ASL_IntType:$rhs);
  let results = (outs ASL_IntType:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` type($result)";
}

class ASL_BitsBinOp<string mnemonic, string desc>
    : ASL_ExprOp<"binop." # mnemonic, [SameOperandsAndResultType]> {
  let summary = desc;
  let arguments = (ins ASL_AnyBitsType:$lhs, ASL_AnyBitsType:$rhs);
  let results = (outs ASL_AnyBitsType:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` type($result)";
}

class ASL_RealBinOp<string mnemonic, string desc>
    : ASL_ExprOp<"binop." # mnemonic, [SameOperandsAndResultType]> {
  let summary = desc;
  let arguments = (ins ASL_RealType:$lhs, ASL_RealType:$rhs);
  let results = (outs ASL_RealType:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` type($result)";
}

class ASL_BoolBinOp<string mnemonic, string desc>
    : ASL_ExprOp<"binop." # mnemonic, [SameOperandsAndResultType]> {
  let summary = desc;
  let arguments = (ins I1:$lhs, I1:$rhs);
  let results = (outs I1:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` type($result)";
}

class ASL_CmpOp<string mnemonic, string desc>
    : ASL_ExprOp<"binop." # mnemonic, [SameTypeOperands]> {
  let summary = desc;
  let arguments = (ins AnyType:$lhs, AnyType:$rhs);
  let results = (outs I1:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` type($lhs)";
}

class ASL_UnopOp<string mnemonic, string desc>
    : ASL_ExprOp<"unop." # mnemonic, [SameOperandsAndResultType]> {
  let summary = desc;
  let arguments = (ins AnyType:$input);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$input attr-dict `:` type($result)";
}

// Literals

def LitIntOp : ASL_ExprOp<"literal.int"> {
  let summary = "Integer literal (arbitrary-precision, stored as string)";
  let arguments = (ins StrAttr:$value);
  let results = (outs ASL_IntType:$result);
  let assemblyFormat = "$value attr-dict `:` type($result)";
}

def LitBoolOp : ASL_ExprOp<"literal.bool"> {
  let summary = "Boolean literal";
  let arguments = (ins BoolAttr:$value);
  let results = (outs I1:$result);
  let assemblyFormat = "$value attr-dict `:` type($result)";
}

def LitRealOp : ASL_ExprOp<"literal.real"> {
  let summary = "Real literal (exact rational, stored as string)";
  let arguments = (ins StrAttr:$value);
  let results = (outs ASL_RealType:$result);
  let assemblyFormat = "$value attr-dict `:` type($result)";
}

def LitBitVectorOp : ASL_ExprOp<"literal.bitvector"> {
  let summary = "Bitvector literal";
  let arguments = (ins StrAttr:$value);
  let results = (outs ASL_BitsType:$result);
  let assemblyFormat = "$value attr-dict `:` type($result)";
}

def LitStringOp : ASL_ExprOp<"literal.string"> {
  let summary = "String literal";
  let arguments = (ins StrAttr:$value);
  let results = (outs ASL_StringType:$result);
  let assemblyFormat = "$value attr-dict `:` type($result)";
}

def LitLabelOp : ASL_ExprOp<"literal.label"> {
  let summary = "Enum label literal";
  let arguments = (ins StrAttr:$value);
  let results = (outs ASL_LabelType:$result);
  let assemblyFormat = "$value attr-dict `:` type($result)";
}

// Variable read (not Pure -- carries MemRead)

def ReadOp : ASL_Op<"read"> {
  let summary = "Read a value from a mutable ref";
  let arguments = (ins Arg<ASL_RefType, "ref", [MemRead]>:$ref);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$ref attr-dict `:` type($ref) `->` type($result)";
  let hasVerifier = 1;
}

// Integer arithmetic (arbitrary precision, no overflow)

def BinopIntAddOp  : ASL_IntBinOp<"int.add",  "Integer addition">;
def BinopIntSubOp  : ASL_IntBinOp<"int.sub",  "Integer subtraction">;
def BinopIntMulOp  : ASL_IntBinOp<"int.mul",  "Integer multiplication">;

// Bitvector arithmetic (unsigned wraparound)

def BinopBitsAddOp : ASL_BitsBinOp<"bits.add", "Bitvector addition">;
def BinopBitsSubOp : ASL_BitsBinOp<"bits.sub", "Bitvector subtraction">;
def BinopBitsMulOp : ASL_BitsBinOp<"bits.mul", "Bitvector multiplication">;

// Real arithmetic (exact rational)

def BinopRealAddOp : ASL_RealBinOp<"real.add", "Real addition">;
def BinopRealSubOp : ASL_RealBinOp<"real.sub", "Real subtraction">;
def BinopRealMulOp : ASL_RealBinOp<"real.mul", "Real multiplication">;

// Bitwise (on bitvectors)

def BinopAndOp : ASL_BitsBinOp<"and", "Bitwise AND">;
def BinopOrOp  : ASL_BitsBinOp<"or",  "Bitwise OR">;
def BinopXorOp : ASL_BitsBinOp<"xor", "Bitwise XOR">;

// Boolean (on i1)

def BinopBandOp : ASL_BoolBinOp<"band", "Boolean AND">;
def BinopBorOp  : ASL_BoolBinOp<"bor",  "Boolean OR">;
def BinopBeqOp  : ASL_BoolBinOp<"beq",  "Boolean equivalence">;
def BinopImplOp : ASL_BoolBinOp<"impl", "Boolean implication">;

// Comparison (polymorphic, returns i1)

def BinopEqOp  : ASL_CmpOp<"eq",  "Equality">;
def BinopNeqOp : ASL_CmpOp<"neq", "Inequality">;
def BinopLtOp  : ASL_CmpOp<"lt",  "Less than">;
def BinopLeqOp : ASL_CmpOp<"leq", "Less than or equal">;
def BinopGtOp  : ASL_CmpOp<"gt",  "Greater than">;
def BinopGeqOp : ASL_CmpOp<"geq", "Greater than or equal">;

// Other arithmetic

def BinopDivOp   : ASL_IntBinOp<"div",   "Exact integer division">;
def BinopDivrmOp : ASL_IntBinOp<"divrm", "Floor division">;
def BinopModOp   : ASL_IntBinOp<"mod",   "Modulo">;
def BinopRdivOp  : ASL_RealBinOp<"rdiv", "Real division">;
def BinopPowOp   : ASL_IntBinOp<"pow",   "Integer exponentiation">;
def BinopRealPowOp : ASL_ExprOp<"binop.real.pow"> {
  let summary = "Real exponentiation (real ^ integer -> real)";
  let arguments = (ins ASL_RealType:$lhs, ASL_IntType:$rhs);
  let results = (outs ASL_RealType:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` functional-type(operands, results)";
}
def BinopShlOp   : ASL_IntBinOp<"shl",   "Shift left">;
def BinopShrOp   : ASL_IntBinOp<"shr",   "Shift right">;
def BinopBicOp   : ASL_BitsBinOp<"bic",  "Bit clear">;

def BinopConcatOp : ASL_ExprOp<"binop.concat"> {
  let summary = "Bitvector concatenation";
  let arguments = (ins ASL_AnyBitsType:$lhs, ASL_AnyBitsType:$rhs);
  let results = (outs ASL_AnyBitsType:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` functional-type(operands, results)";
}

// Unary ops

def UnopBnotOp : ASL_UnopOp<"bnot", "Boolean NOT">;
def UnopNegOp  : ASL_UnopOp<"neg",  "Integer/real negation">;
def UnopNotOp  : ASL_UnopOp<"not",  "Bitwise NOT">;

// Slice constructors (produce !asl.slice)

def SliceSingleOp : ASL_ExprOp<"slice.single"> {
  let summary = "Single-index slice";
  let arguments = (ins ASL_IntType:$index);
  let results = (outs ASL_SliceType:$result);
  let assemblyFormat = "$index attr-dict `:` functional-type(operands, results)";
}

def SliceRangeOp : ASL_ExprOp<"slice.range"> {
  let summary = "Range slice (hi:lo)";
  let arguments = (ins ASL_IntType:$hi, ASL_IntType:$lo);
  let results = (outs ASL_SliceType:$result);
  let assemblyFormat = "$hi `,` $lo attr-dict `:` functional-type(operands, results)";
}

def SliceLengthOp : ASL_ExprOp<"slice.length"> {
  let summary = "Length-based slice (start +: length)";
  let arguments = (ins ASL_IntType:$start, ASL_IntType:$length);
  let results = (outs ASL_SliceType:$result);
  let assemblyFormat = "$start `,` $length attr-dict `:` functional-type(operands, results)";
}

def SliceStarOp : ASL_ExprOp<"slice.star"> {
  let summary = "Star slice (factor *: length)";
  let arguments = (ins ASL_IntType:$factor, ASL_IntType:$length);
  let results = (outs ASL_SliceType:$result);
  let assemblyFormat = "$factor `,` $length attr-dict `:` functional-type(operands, results)";
}

def ExprSliceOp : ASL_ExprOp<"expr.slice"> {
  let summary = "Apply slices to a bitvector or integer";
  let arguments = (ins AnyType:$base, Variadic<ASL_SliceType>:$slices);
  let results = (outs ASL_AnyBitsType:$result);
  let assemblyFormat = "$base `[` $slices `]` attr-dict `:` functional-type(operands, results)";
}

// Call expression (not Pure -- calls can have side effects)

def ExprCallOp : ASL_Op<"expr.call"> {
  let summary = "Function call that returns a value";
  let arguments = (ins
    FlatSymbolRefAttr:$callee,
    Variadic<AnyType>:$args,
    I64Attr:$params_count,
    SubprogramTypeAttr:$call_type
  );
  let results = (outs AnyType:$result);
  let assemblyFormat = "$callee `(` $args `)` attr-dict `:` functional-type($args, results)";
}

// Conditional expression (region-based, not Pure)

def ExprCondOp : ASL_Op<"expr.cond", [RecursiveMemoryEffects]> {
  let summary = "Conditional expression with lazy evaluation";
  let arguments = (ins I1:$cond);
  let results = (outs AnyType:$result);
  let regions = (region AnyRegion:$thenRegion, AnyRegion:$elseRegion);
  let assemblyFormat = "$cond `:` type($cond) `->` type($result) $thenRegion `else` $elseRegion attr-dict";
}

// Data access

def GetArrayOp : ASL_ExprOp<"get_array"> {
  let summary = "Index into an array";
  let arguments = (ins AnyType:$base, AnyType:$index);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$base `[` $index `]` attr-dict `:` functional-type(operands, results)";
}

def GetEnumArrayOp : ASL_ExprOp<"get_enum_array"> {
  let summary = "Enum-index into an array";
  let arguments = (ins AnyType:$base, AnyType:$key);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$base `[` $key `]` attr-dict `:` functional-type(operands, results)";
}

def GetFieldOp : ASL_ExprOp<"get_field"> {
  let summary = "Access a record field";
  let arguments = (ins AnyType:$base, StrAttr:$field);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$base `,` $field attr-dict `:` functional-type(operands, results)";
}

def GetFieldsOp : ASL_ExprOp<"get_fields"> {
  let summary = "Access multiple record fields";
  let arguments = (ins AnyType:$base, ArrayAttr:$fields);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$base `,` $fields attr-dict `:` functional-type(operands, results)";
}

def GetCollectionFieldsOp : ASL_ExprOp<"get_collection_fields"> {
  let summary = "Access global collection fields";
  let arguments = (ins StrAttr:$name, ArrayAttr:$fields);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$name `,` $fields attr-dict `:` type($result)";
}

def GetItemOp : ASL_ExprOp<"get_item"> {
  let summary = "Access a tuple element by index";
  let arguments = (ins AnyType:$base, I64Attr:$index);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$base `,` $index attr-dict `:` functional-type(operands, results)";
}

// Constructors

def ExprRecordOp : ASL_ExprOp<"expr.record"> {
  let summary = "Construct a record value";
  let arguments = (ins TypeAttr:$record_type, ArrayAttr:$field_names,
                       Variadic<AnyType>:$values);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$record_type $field_names `(` $values `)` attr-dict `:` `(` type($values) `)` `->` type($result)";
}

def ExprTupleOp : ASL_ExprOp<"expr.tuple"> {
  let summary = "Construct a tuple value";
  let arguments = (ins Variadic<AnyType>:$values);
  let results = (outs AnyType:$result);
  let assemblyFormat = "`(` $values `)` attr-dict `:` functional-type($values, results)";
}

def ExprArrayOp : ASL_ExprOp<"expr.array"> {
  let summary = "Construct an array filled with a value";
  let arguments = (ins AnyType:$value, AnyType:$length);
  let results = (outs AnyType:$result);
  let assemblyFormat = "`[` $value `,` $length `]` attr-dict `:` functional-type(operands, results)";
}

def ExprEnumArrayOp : ASL_ExprOp<"expr.enum_array"> {
  let summary = "Construct an enum-indexed array";
  let arguments = (ins StrAttr:$enum_name, ArrayAttr:$labels, AnyType:$value);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$enum_name $labels `=` $value attr-dict `:` functional-type(operands, results)";
}

// ATC (Asserted Type Conversion)

def ATCOp : ASL_ExprOp<"atc"> {
  let summary = "Generic asserted type conversion";
  let arguments = (ins AnyType:$expr, TypeAttr:$target_type);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$expr `as` $target_type attr-dict `:` type($expr) `->` type($result)";
}

def ATCIntOp : ASL_Op<"atc.int", [RecursiveMemoryEffects]> {
  let summary = "Integer ATC with constraint region";
  let arguments = (ins AnyType:$expr);
  let results = (outs AnyType:$result);
  let regions = (region AnyRegion:$constraints);
  let assemblyFormat = "$expr $constraints attr-dict `:` type($expr) `->` type($result)";
}

def ATCBitsOp : ASL_ExprOp<"atc.bits"> {
  let summary = "Bitvector ATC with width";
  let arguments = (ins AnyType:$expr, AnyType:$width);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$expr `,` $width attr-dict `:` functional-type(operands, results)";
}

def ATCArrayOp : ASL_ExprOp<"atc.array"> {
  let summary = "Array ATC with length";
  let arguments = (ins AnyType:$expr, AnyType:$length);
  let results = (outs AnyType:$result);
  let assemblyFormat = "$expr `,` $length attr-dict `:` functional-type(operands, results)";
}

// Arbitrary value (UNKNOWN in ASL)

def ArbitraryOp : ASL_ExprOp<"arbitrary"> {
  let summary = "Non-deterministic value of a given type";
  let results = (outs AnyType:$result);
  let assemblyFormat = "type($result) attr-dict";
}

// Leaf pattern ops (produce i1)

def PatAllOp : ASL_ExprOp<"pat.all"> {
  let summary = "Wildcard pattern -- always matches";
  let arguments = (ins AnyType:$val);
  let results = (outs I1:$result);
  let assemblyFormat = "$val attr-dict `:` functional-type(operands, results)";
}

def PatSingleOp : ASL_ExprOp<"pat.single"> {
  let summary = "Exact-match pattern";
  let arguments = (ins AnyType:$val, AnyType:$cmp);
  let results = (outs I1:$result);
  let assemblyFormat = "$val `,` $cmp attr-dict `:` functional-type(operands, results)";
}

def PatMaskOp : ASL_ExprOp<"pat.mask"> {
  let summary = "Bitmask pattern (e.g. \"10xx\")";
  let arguments = (ins AnyType:$val, StrAttr:$mask);
  let results = (outs I1:$result);
  let assemblyFormat = "$val $mask attr-dict `:` functional-type(operands, results)";
}

def PatGeqOp : ASL_ExprOp<"pat.geq"> {
  let summary = "Greater-or-equal pattern";
  let arguments = (ins AnyType:$val, AnyType:$bound);
  let results = (outs I1:$result);
  let assemblyFormat = "$val `,` $bound attr-dict `:` functional-type(operands, results)";
}

def PatLeqOp : ASL_ExprOp<"pat.leq"> {
  let summary = "Less-or-equal pattern";
  let arguments = (ins AnyType:$val, AnyType:$bound);
  let results = (outs I1:$result);
  let assemblyFormat = "$val `,` $bound attr-dict `:` functional-type(operands, results)";
}

def PatRangeOp : ASL_ExprOp<"pat.range"> {
  let summary = "Range pattern (lo..hi)";
  let arguments = (ins AnyType:$val, AnyType:$lo, AnyType:$hi);
  let results = (outs I1:$result);
  let assemblyFormat = "$val `,` $lo `,` $hi attr-dict `:` functional-type(operands, results)";
}

// Composite pattern ops (use regions for sub-patterns)

def PatAnyOp : ASL_Op<"pat.any", [RecursiveMemoryEffects, NoTerminator]> {
  let summary = "Disjunction -- matches if any sub-pattern matches";
  let arguments = (ins AnyType:$val);
  let results = (outs I1:$result);
  let regions = (region AnyRegion:$patterns);
  let assemblyFormat = "$val $patterns attr-dict `:` functional-type(operands, results)";
}

def PatNotOp : ASL_Op<"pat.not", [RecursiveMemoryEffects, NoTerminator]> {
  let summary = "Negation of sub-pattern";
  let arguments = (ins AnyType:$val);
  let results = (outs I1:$result);
  let regions = (region AnyRegion:$pattern);
  let assemblyFormat = "$val $pattern attr-dict `:` functional-type(operands, results)";
}

def PatTupleOp : ASL_Op<"pat.tuple", [RecursiveMemoryEffects, NoTerminator]> {
  let summary = "Element-wise tuple matching";
  let arguments = (ins AnyType:$val);
  let results = (outs I1:$result);
  let regions = (region AnyRegion:$patterns);
  let assemblyFormat = "$val $patterns attr-dict `:` functional-type(operands, results)";
}

// Pattern match expression

def ExprPatternOp : ASL_Op<"expr.pattern", [RecursiveMemoryEffects, NoTerminator]> {
  let summary = "EPattern: test whether a value matches a pattern";
  let arguments = (ins AnyType:$val);
  let results = (outs I1:$result);
  let regions = (region AnyRegion:$match);
  let assemblyFormat = "$val `match` $match attr-dict `:` functional-type(operands, results)";
}

// Yield (terminates regions in expr.cond, atc.int, etc.)

def YieldOp : ASL_Op<"yield", [Pure, ReturnLike, Terminator,
    ParentOneOf<["ExprCondOp", "ATCIntOp", "WhileOp", "RepeatOp"]>
]> {
  let summary = "Yield a value from a region";
  let arguments = (ins Variadic<AnyType>:$results);
  let builders = [OpBuilder<(ins), [{ /* nothing to do */ }]>];
  let assemblyFormat = "attr-dict ($results^ `:` type($results))?";
}

#endif // SLKIT_DIALECT_ASL_ASLEXPRESSIONS_TD
