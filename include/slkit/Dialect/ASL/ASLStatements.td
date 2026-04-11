#ifndef SLKIT_DIALECT_ASL_ASLSTATEMENTS_TD
#define SLKIT_DIALECT_ASL_ASLSTATEMENTS_TD

include "slkit/Dialect/ASL/ASLDialect.td"
include "slkit/Dialect/ASL/ASLTypes.td"
include "slkit/Dialect/ASL/ASLAttributes.td"
include "mlir/Interfaces/SideEffectInterfaces.td"

def DeclOp : ASL_StmtOp<"decl"> {
  let summary = "Variable declaration, returns !asl.ref<T>";
  let arguments = (ins StrAttr:$name, DeclKeywordAttr:$keyword,
                       Optional<AnyType>:$init);
  let results = (outs ASL_RefType:$result);
  let assemblyFormat = "$name (`=` $init^ `:` type($init))? attr-dict `:` type($result)";
}

def AssignOp : ASL_StmtOp<"assign"> {
  let summary = "Write a value through an l-expression ref";
  let arguments = (ins
    Arg<ASL_RefType, "target ref", [MemWrite]>:$lexpr,
    AnyType:$value
  );
  let assemblyFormat = "$lexpr `,` $value attr-dict `:` type($lexpr) `,` type($value)";
}

def CallStmtOp : ASL_StmtOp<"call_stmt"> {
  let summary = "Procedure call (no return value)";
  let arguments = (ins
    FlatSymbolRefAttr:$callee,
    Variadic<AnyType>:$args,
    I64Attr:$params_count,
    SubprogramTypeAttr:$call_type
  );
  let assemblyFormat = "$callee `(` $args `)` attr-dict `:` `(` type($args) `)`";
}

def ReturnOp : ASL_StmtOp<"return", [Terminator]> {
  let summary = "Return from function";
  let arguments = (ins Optional<AnyType>:$value);
  let assemblyFormat = "attr-dict ($value^ `:` type($value))?";
}

def IfOp : ASL_StmtOp<"if", [RecursiveMemoryEffects]> {
  let summary = "If/else statement";
  let arguments = (ins I1:$cond);
  let regions = (region AnyRegion:$thenRegion, AnyRegion:$elseRegion);
  let assemblyFormat = "$cond `:` type($cond) $thenRegion `else` $elseRegion attr-dict";
}

def ForOp : ASL_StmtOp<"for", [RecursiveMemoryEffects]> {
  let summary = "For loop with ref block argument for the index";
  let arguments = (ins
    StrAttr:$index_name,
    AnyType:$start,
    AnyType:$end,
    ForDirectionAttr:$dir
  );
  let regions = (region AnyRegion:$body);
  let hasCustomAssemblyFormat = 1;
}

def WhileOp : ASL_StmtOp<"while", [RecursiveMemoryEffects]> {
  let summary = "While loop";
  let description = [{
    The condition region is evaluated before each iteration and must yield
    an i1 via `asl.yield`. If true, the body region executes and the loop
    repeats. If false, the loop exits.
  }];
  let regions = (region AnyRegion:$cond, AnyRegion:$body);
  let assemblyFormat = "$cond `do` $body attr-dict";
}

def RepeatOp : ASL_StmtOp<"repeat", [RecursiveMemoryEffects]> {
  let summary = "Repeat-until loop";
  let description = [{
    The body region executes first, then the condition region is evaluated
    and must yield an i1 via `asl.yield`. If true, the loop exits. If false,
    the loop repeats.
  }];
  let regions = (region AnyRegion:$body, AnyRegion:$cond);
  let assemblyFormat = "$body `until` $cond attr-dict";
}

def ThrowOp : ASL_StmtOp<"throw", [Terminator]> {
  let summary = "Throw an exception";
  let arguments = (ins AnyType:$expr);
  let assemblyFormat = "$expr attr-dict `:` type($expr)";
}

def TryOp : ASL_StmtOp<"try", [RecursiveMemoryEffects]> {
  let summary = "Try/catch/otherwise exception handling";
  let arguments = (ins
    ArrayAttr:$catch_names,
    ArrayAttr:$catch_types,
    OptionalAttr<UnitAttr>:$has_otherwise
  );
  let regions = (region
    AnyRegion:$body,
    VariadicRegion<AnyRegion>:$handlers
  );
  let hasCustomAssemblyFormat = 1;
  let hasVerifier = 1;
}

def AssertOp : ASL_StmtOp<"assert"> {
  let summary = "Runtime assertion";
  let arguments = (ins I1:$expr);
  let assemblyFormat = "$expr attr-dict `:` type($expr)";
}

def PrintOp : ASL_StmtOp<"print"> {
  let summary = "Print statement";
  let arguments = (ins Variadic<AnyType>:$args, BoolAttr:$newline, BoolAttr:$debug);
  let assemblyFormat = "`(` $args `)` attr-dict `:` `(` type($args) `)`";
}

def UnreachableOp : ASL_StmtOp<"unreachable", [Terminator]> {
  let summary = "Mark unreachable code";
  let assemblyFormat = "attr-dict";
}

def StmtPragmaOp : ASL_StmtOp<"stmt.pragma"> {
  let summary = "Statement-level pragma";
  let arguments = (ins StrAttr:$name, Variadic<AnyType>:$args);
  let assemblyFormat = "$name `(` $args `)` attr-dict `:` `(` type($args) `)`";
}

#endif // SLKIT_DIALECT_ASL_ASLSTATEMENTS_TD
