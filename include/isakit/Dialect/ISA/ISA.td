//===- ISA.td - Specification language constructs ----------*- tablegen -*-===//
//
// The isa dialect holds the constructs of specification languages that the
// ap, var, and upstream dialects do not cover: dynamic errors,
// nondeterminism, printing, strings, enumerations, arrays with a runtime
// length, and exceptions.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_DIALECT_ISA_ISA_TD
#define ISAKIT_DIALECT_ISA_ISA_TD

include "mlir/IR/AttrTypeBase.td"
include "mlir/IR/BuiltinAttributes.td"
include "mlir/IR/EnumAttr.td"
include "mlir/IR/OpBase.td"
include "mlir/IR/SymbolInterfaces.td"
include "mlir/Interfaces/CallInterfaces.td"
include "mlir/Interfaces/ControlFlowInterfaces.td"
include "mlir/Interfaces/InferTypeOpInterface.td"
include "mlir/Interfaces/SideEffectInterfaces.td"

def ISA_Dialect : Dialect {
  let name = "isa";
  let cppNamespace = "::isakit::isa";
  let summary = "Specification language constructs";
  let dependentDialects = ["::isakit::ap::APDialect",
                           "::circt::hw::HWDialect"];
  let useDefaultTypePrinterParser = 1;
  let hasConstantMaterializer = 1;
  let hasCanonicalizer = 1;
  let hasOperationAttrVerify = 1;
}

def ISA_APIntType : Type<CPred<"::llvm::isa<::isakit::ap::IntType>($_self)">,
                         "!ap.int", "::isakit::ap::IntType"> {
  let builderCall = "$_builder.getType<::isakit::ap::IntType>()";
}

def ISA_StructType : Type<CPred<"::llvm::isa<::circt::hw::StructType>($_self)">,
                          "hw.struct", "::circt::hw::StructType">;

def ISA_NondeterminismResource
    : Resource<"::isakit::isa::NondeterminismResource">;

def ISA_ErrorCode : I64EnumAttr<"ErrorCode", "dynamic error code", [
  I64EnumAttrCase<"DAF", 0>,
  I64EnumAttrCase<"TAF", 1>,
  I64EnumAttrCase<"AET", 2>,
  I64EnumAttrCase<"BO", 3>,
  I64EnumAttrCase<"OSA", 4>,
  I64EnumAttrCase<"NAL", 5>,
  I64EnumAttrCase<"BI", 6>,
  I64EnumAttrCase<"LE", 7>,
  I64EnumAttrCase<"UNR", 8>
]> {
  let cppNamespace = "::isakit::isa";
}

//===----------------------------------------------------------------------===//
// Types
//===----------------------------------------------------------------------===//

class ISA_Type<string name, string typeMnemonic>
    : TypeDef<ISA_Dialect, name> {
  let mnemonic = typeMnemonic;
}

def ISA_StringType : ISA_Type<"String", "string"> {
  let summary = "a string";
}

def ISA_EnumType : ISA_Type<"Enum", "enum"> {
  let summary = "an enumeration";
  let description = [{
    An enumeration with its name and its labels in order.

    ```mlir
    !isa.enum<"Color", ["Red", "Green", "Blue"]>
    ```
  }];
  let parameters = (ins "::mlir::StringAttr":$name,
                        "::mlir::ArrayAttr":$labels);
  let assemblyFormat = "`<` $name `,` $labels `>`";
  let genVerifyDecl = 1;
  let extraClassDeclaration = [{
    /// Returns the position of a label, or nullopt if it is not a label.
    std::optional<unsigned> getLabelIndex(::llvm::StringRef label) const;
  }];
}

def ISA_ArrayType : ISA_Type<"Array", "array"> {
  let summary = "an array whose length is a runtime value";
  let parameters = (ins "::mlir::Type":$elementType);
  let assemblyFormat = "`<` $elementType `>`";
}

def ISA_ExceptionType : ISA_Type<"Exception", "exception"> {
  let summary = "an exception of any exception type";
}

//===----------------------------------------------------------------------===//
// Operations
//===----------------------------------------------------------------------===//

class ISA_Op<string mnemonic, list<Trait> traits = []>
    : Op<ISA_Dialect, mnemonic, traits>;

// Errors, nondeterminism, and printing.

def ISA_AssertOp : ISA_Op<"assert", [MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "a dynamic error when a condition is false";
  let description = [{
    The code classifies the error as the reference interpreter does.
  }];
  let arguments = (ins I1:$condition, StrAttr:$message, ISA_ErrorCode:$code);
  let assemblyFormat = "$condition `,` $message $code attr-dict";
  let hasCanonicalizeMethod = 1;
}

def ISA_UnreachableOp : ISA_Op<"unreachable", [Terminator]> {
  let summary = "a dynamic error";
  let arguments = (ins StrAttr:$message, ISA_ErrorCode:$code);
  let assemblyFormat = "$message $code attr-dict";
}

def ISA_ArbitraryOp : ISA_Op<"arbitrary"> {
  let summary = "an unspecified value";
  let description = [{
    An unspecified value of the result type, which may differ each time the
    operation runs. The operation is removed when unused but never merged with
    another.

    The shape operands describe the value in a pre-order traversal of the
    result type: the width of each bitvector, the length of each array
    followed by the shape of its elements, and the inclusive ranges of each
    integer as pairs of bounds. `ranges` gives the number of ranges of each
    integer in the same order, where zero means unconstrained. The shape must
    describe a type with a value, which the importer checks before the
    operation.

    ```mlir
    %0 = isa.arbitrary(%w) : !ap.bits
    %1 = isa.arbitrary(%lo, %hi) ranges [1] : !ap.int
    ```
  }];
  let arguments = (ins Variadic<ISA_APIntType>:$shape,
                       OptionalAttr<DenseI64ArrayAttr>:$ranges);
  let results = (outs Res<AnyType, "",
                          [MemAlloc<ISA_NondeterminismResource>]>:$result);
  let assemblyFormat = [{
    (`(` $shape^ `)`)? (`ranges` $ranges^)? attr-dict `:`
    qualified(type($result))
  }];
  let hasVerifier = 1;
}

def ISA_CutOp : ISA_Op<"cut", [MemoryEffects<[MemRead, MemWrite]>]> {
  let summary = "an abstract operation";
  let description = [{
    A call to a function that a specialization leaves abstract. The callee
    names the function of the dynamic IR without the suffix that tells
    overloads apart, and the static IR does not contain it. The backends
    model the operation without its body. `setter` marks the setter of an
    accessor, and `parameters` holds the static values of the parameters of
    the callee, which are not operands. The discardable attribute `isa.names`
    holds the names of the arguments of the callee that are operands, with an
    empty name for an unnamed argument.

    ```mlir
    %r = isa.cut @Mem(%address, %desc) parameters [64]
        : (i64, !hw.struct<...>) -> i64
    ```
  }];
  let arguments = (ins FlatSymbolRefAttr:$callee, Variadic<AnyType>:$args,
                       UnitAttr:$setter,
                       OptionalAttr<DenseI64ArrayAttr>:$parameters);
  let results = (outs Variadic<AnyType>:$results);
  let assemblyFormat = [{
    $callee `(` $args `)` (`setter` $setter^)? (`parameters` $parameters^)?
    attr-dict `:` functional-type($args, $results)
  }];
}

def ISA_PrintOp : ISA_Op<"print", [MemoryEffects<[MemWrite]>]> {
  let summary = "prints values";
  let arguments = (ins Variadic<AnyType>:$args, UnitAttr:$newline,
                       UnitAttr:$debug);
  let hasVerifier = 1;
  let assemblyFormat = [{
    (`newline` $newline^)? (`debug` $debug^)?
    `(` ($args^ `:` qualified(type($args)))? `)` attr-dict
  }];
}

// Strings.

def ISA_StringConstantOp : ISA_Op<"string.constant", [Pure, ConstantLike]> {
  let summary = "a string constant";
  let arguments = (ins StrAttr:$value);
  let results = (outs ISA_StringType:$result);
  let assemblyFormat = "$value attr-dict";
  let hasFolder = 1;
}

def ISA_StringConcatOp : ISA_Op<"string.concat", [Pure]> {
  let summary = "string concatenation";
  let arguments = (ins ISA_StringType:$lhs, ISA_StringType:$rhs);
  let results = (outs ISA_StringType:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict";
  let hasFolder = 1;
}

def ISA_StringEqOp : ISA_Op<"string.eq", [Pure, Commutative]> {
  let summary = "string equality";
  let arguments = (ins ISA_StringType:$lhs, ISA_StringType:$rhs);
  let results = (outs I1:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict";
  let hasFolder = 1;
}

def ISA_ToStringOp : ISA_Op<"to_string", [Pure]> {
  let summary = "the printed form of a value";
  let description = [{
    The printed form of an integer, rational, boolean, bitvector, enumeration
    label, or string, as printed by the reference interpreter of the source
    language.
  }];
  let arguments = (ins AnyType:$value);
  let results = (outs ISA_StringType:$result);
  let assemblyFormat = "$value attr-dict `:` qualified(type($value))";
  let hasVerifier = 1;
  let hasFolder = 1;
}

// Bitvectors.

def ISA_ClmulOp : ISA_Op<"clmul", [Pure]> {
  let summary = "carry-less multiplication";
  let description = [{
    The product of the operands as polynomials over GF(2), the static form of
    `ap.bits.clmul`. The width of the result is the sum of the widths of the
    operands, and the result is the exclusive or of `rhs`, zero extended to
    that width and shifted left by `i`, for each set bit `i` of `lhs`.

    ```mlir
    %p = isa.clmul %a, %b : (i64, i64) -> i128
    ```
  }];
  let arguments = (ins AnySignlessInteger:$lhs, AnySignlessInteger:$rhs);
  let results = (outs AnySignlessInteger:$result);
  let assemblyFormat = [{
    $lhs `,` $rhs attr-dict `:` `(` type($lhs) `,` type($rhs) `)` `->`
    type($result)
  }];
  let hasVerifier = 1;
}

// Enumerations.

def ISA_EnumConstantOp : ISA_Op<"enum.constant", [Pure, ConstantLike]> {
  let summary = "a label of an enumeration";
  let arguments = (ins StrAttr:$label);
  let results = (outs ISA_EnumType:$result);
  let assemblyFormat = "$label attr-dict `:` qualified(type($result))";
  let hasVerifier = 1;
  let hasFolder = 1;
}

def ISA_EnumEqOp : ISA_Op<"enum.eq", [Pure, Commutative, SameTypeOperands]> {
  let summary = "enumeration equality";
  let arguments = (ins ISA_EnumType:$lhs, ISA_EnumType:$rhs);
  let results = (outs I1:$result);
  let assemblyFormat = "$lhs `,` $rhs attr-dict `:` qualified(type($lhs))";
  let hasFolder = 1;
}

def ISA_EnumIndexOp : ISA_Op<"enum.index", [Pure]> {
  let summary = "the position of a label, from zero";
  let arguments = (ins ISA_EnumType:$value);
  let results = (outs ISA_APIntType:$result);
  let assemblyFormat = "$value attr-dict `:` qualified(type($value))";
  let hasFolder = 1;
}

// Arrays.

class ISA_ArrayElementMatch<string array, string element>
    : TypesMatchWith<"the element type matches the array", array, element,
                     "::llvm::cast<ArrayType>($_self).getElementType()">;

def ISA_ArrayFillOp : ISA_Op<"array.fill", [
    Pure, ISA_ArrayElementMatch<"result", "value">]> {
  let summary = "an array of copies of a value";
  let description = "The precondition is that the length is not negative.";
  let arguments = (ins ISA_APIntType:$length, AnyType:$value);
  let results = (outs ISA_ArrayType:$result);
  let assemblyFormat = [{
    $length `,` $value attr-dict `:` qualified(type($result))
  }];
}

def ISA_ArrayLengthOp : ISA_Op<"array.length", [Pure]> {
  let summary = "the length of an array";
  let arguments = (ins ISA_ArrayType:$array);
  let results = (outs ISA_APIntType:$result);
  let assemblyFormat = "$array attr-dict `:` qualified(type($array))";
  let hasFolder = 1;
  let hasCanonicalizer = 1;
}

def ISA_ArrayGetOp : ISA_Op<"array.get", [
    Pure, ISA_ArrayElementMatch<"array", "result">]> {
  let summary = "an element of an array";
  let description = [{
    The precondition is that the index lies in `[0, length)`.
  }];
  let arguments = (ins ISA_ArrayType:$array, ISA_APIntType:$index);
  let results = (outs AnyType:$result);
  let assemblyFormat = [{
    $array `[` $index `]` attr-dict `:` qualified(type($array))
  }];
  let hasFolder = 1;
}

def ISA_ArraySetOp : ISA_Op<"array.set", [
    Pure, AllTypesMatch<["array", "result"]>,
    ISA_ArrayElementMatch<"array", "value">]> {
  let summary = "an array with an element replaced";
  let description = [{
    The precondition is that the index lies in `[0, length)`.
  }];
  let arguments = (ins ISA_ArrayType:$array, ISA_APIntType:$index,
                       AnyType:$value);
  let results = (outs ISA_ArrayType:$result);
  let assemblyFormat = [{
    $array `[` $index `]` `,` $value attr-dict `:` qualified(type($array))
  }];
}

def ISA_ArrayAssumeLengthOp : ISA_Op<"array.assume_length", [
    Pure, AllTypesMatch<["array", "result"]>]> {
  let summary = "an array proved to have a length";
  let arguments = (ins ISA_ArrayType:$array, ISA_APIntType:$length);
  let results = (outs ISA_ArrayType:$result);
  let assemblyFormat = [{
    $array `,` $length attr-dict `:` qualified(type($array))
  }];
}

// Exceptions.

def ISA_ExceptionTypeOp : ISA_Op<"exception_type", [
    SymbolName, SymbolVisibility, Symbol]> {
  let summary = "declares an exception type";
  let arguments = (ins SymbolNameAttr:$sym_name,
                       OptionalAttr<StrAttr>:$sym_visibility,
                       TypeAttrOf<ISA_StructType>:$payload);
  let assemblyFormat = [{
    custom<Visibility>($sym_visibility) `` $sym_name attr-dict `:` $payload
  }];
}

def ISA_ExceptionCreateOp : ISA_Op<"exception.create", [
    Pure, DeclareOpInterfaceMethods<SymbolUserOpInterface>]> {
  let summary = "an exception of a given type";
  let arguments = (ins FlatSymbolRefAttr:$exception_type,
                       ISA_StructType:$payload);
  let results = (outs ISA_ExceptionType:$result);
  let assemblyFormat = [{
    $exception_type `(` $payload `)` attr-dict `:` qualified(type($payload))
  }];
}

def ISA_ExceptionIsOp : ISA_Op<"exception.is", [
    Pure, DeclareOpInterfaceMethods<SymbolUserOpInterface>]> {
  let summary = "whether an exception has a given type";
  let arguments = (ins ISA_ExceptionType:$exception,
                       FlatSymbolRefAttr:$exception_type);
  let results = (outs I1:$result);
  let assemblyFormat = "$exception `,` $exception_type attr-dict";
  let hasFolder = 1;
}

def ISA_ExceptionPayloadOp : ISA_Op<"exception.payload", [
    Pure, DeclareOpInterfaceMethods<SymbolUserOpInterface>]> {
  let summary = "the payload of an exception";
  let description = [{
    The precondition is that the exception has the given type.
  }];
  let arguments = (ins ISA_ExceptionType:$exception,
                       FlatSymbolRefAttr:$exception_type);
  let results = (outs ISA_StructType:$result);
  let assemblyFormat = [{
    $exception `,` $exception_type attr-dict `:` qualified(type($result))
  }];
  let hasFolder = 1;
}

def ISA_ThrowOp : ISA_Op<"throw", [Terminator]> {
  let summary = "leaves the function with an exception";
  let arguments = (ins ISA_ExceptionType:$exception);
  let assemblyFormat = "$exception attr-dict";
}

def ISA_InvokeOp : ISA_Op<"invoke", [
    Terminator, AttrSizedOperandSegments,
    DeclareOpInterfaceMethods<CallOpInterface>,
    DeclareOpInterfaceMethods<BranchOpInterface>,
    DeclareOpInterfaceMethods<SymbolUserOpInterface>]> {
  let summary = "a call that may raise an exception";
  let description = [{
    Calls a function. When the call completes normally, control continues at
    the normal successor with the normal operands, and the results are
    available where the edge to the normal successor dominates. Verifying
    uses outside the normal successor computes dominance for the function.
    When the call
    raises an exception, control continues at the unwind successor, whose
    first argument receives the exception and whose remaining arguments
    receive the unwind operands.

    ```mlir
    %r = isa.invoke @f(%x) to ^normal unwind ^handler(%y : !ap.int)
        : (!ap.int) -> !ap.int
    ```
  }];
  let arguments = (ins FlatSymbolRefAttr:$callee,
                       Variadic<AnyType>:$callee_operands,
                       Variadic<AnyType>:$normalDestOperands,
                       Variadic<AnyType>:$unwindDestOperands,
                       OptionalAttr<DictArrayAttr>:$arg_attrs,
                       OptionalAttr<DictArrayAttr>:$res_attrs);
  let results = (outs Variadic<AnyType>:$results);
  let successors = (successor AnySuccessor:$normalDest,
                              AnySuccessor:$unwindDest);
  let assemblyFormat = [{
    $callee `(` $callee_operands `)`
    `to` $normalDest (`(` $normalDestOperands^ `:` type($normalDestOperands)
    `)`)?
    `unwind` $unwindDest (`(` $unwindDestOperands^ `:`
    type($unwindDestOperands) `)`)?
    prop-dict attr-dict `:` functional-type($callee_operands, $results)
  }];
  let hasVerifier = 1;
}

#endif // ISAKIT_DIALECT_ISA_ISA_TD
