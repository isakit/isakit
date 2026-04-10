# `ecf` Dialect -- Exceptional Control Flow

The `ecf` dialect provides structured operations for exception handling:
throwing, catching, and propagating exceptions. It is the high-level counterpart
to LLVM's `invoke`/`landingpad` mechanism: where LLVM encodes exception flow as
unstructured CFG edges, `ecf` preserves the nested try/catch/throw structure.

Normal control flow (conditionals, loops, branches) belongs in `scf`/`cf`. The
`ecf` dialect covers control flow that is _exceptional_: non-local exits driven
by thrown exception values that are dispatched by type name.

## No New Types

Exception payloads reuse existing type infrastructure (e.g., `!hw.struct<...>`
for records with named fields). Exception identity for catch dispatch is tracked
by a symbol reference attribute, not by the MLIR type system. Two exceptions
with identical field layouts but different names are distinct.

## Operations

### `ecf.throw` -- throw an exception

Terminates the current block by throwing a named exception with a payload value.
Control transfers to the nearest enclosing `ecf.try` whose catch list includes a
matching exception type name. If no match is found, the exception propagates to
the next enclosing `ecf.try`, and so on up the call stack.

```mlir
ecf.throw @ExceptionName(%payload : !hw.struct<code: i32>)
```

| Argument   | Kind      | Description                                     |
|------------|-----------|-------------------------------------------------|
| `name`     | attribute | Symbol reference identifying the exception type |
| `payload`  | operand   | Exception value (typically `!hw.struct<...>`)    |

**Traits**: `Terminator`.

### `ecf.try` -- try-catch-otherwise

Region-based try-catch construct. Contains a body region and zero or more catch
handler regions, each guarded by an exception type name. An optional `otherwise`
region catches any exception not matched by a named handler.

```mlir
ecf.try {
  // body: protected code that may throw
  ...
  ecf.yield
} catch @ExcType1(%e : !hw.struct<code: i32>) {
  // handler for ExcType1; %e is the exception payload
  ...
  ecf.yield
} catch @ExcType2(%e : !hw.struct<msg: !hw.struct<...>>) {
  // handler for ExcType2
  ...
  ecf.yield
} otherwise {
  // default handler (no payload binding)
  ...
  ecf.yield
}
```

| Component    | Description                                                                 |
|--------------|-----------------------------------------------------------------------------|
| Body         | Region 0. Protected code. Terminal blocks end with `ecf.yield` or `ecf.throw`. |
| Catch        | Regions 1..N. One per exception type. Receives the payload as a block argument. |
| Otherwise    | Optional last region. Matches any unhandled exception. No block argument.   |
| `catch_types`| Array attribute of symbol references `[@ExcType1, @ExcType2, ...]`, one per catch region. |
| Results      | Optional. If present, every region must yield the same types.               |

**Traits**: `RegionBranchOpInterface`, `RecursiveMemoryEffects`.

**Semantics**:

1. Execute the body region.
2. If the body completes via `ecf.yield`, results flow to the parent and
   no catch/otherwise region runs.
3. If the body executes `ecf.throw @T(...)`, check catch regions in order.
   The first region whose type name matches `@T` receives control with the
   payload as its block argument.
4. If no named catcher matches and an `otherwise` region exists, it runs.
5. If nothing matches, the exception propagates out of the `ecf.try` to the
   next enclosing handler.

**Results**: When `ecf.try` produces results, every region (body, each catcher,
otherwise) must terminate with an `ecf.yield` that provides the same result
types. This mirrors `scf.if` semantics. When used as a pure statement (the
common case), there are no results and `ecf.yield` takes no operands.

**Handler re-throw**: An `ecf.throw` inside a catch or otherwise region
propagates to the _next enclosing_ `ecf.try`, not to a sibling handler within
the same `ecf.try`.

### `ecf.yield` -- terminate a region

Terminates a region within `ecf.try`, optionally yielding results to the parent
operation. Analogous to `scf.yield`.

```mlir
ecf.yield
ecf.yield %val : i32
ecf.yield %a, %b : i32, i64
```

**Traits**: `Terminator`, `ReturnLike`.

## Region Control Flow

All regions (body, catchers, otherwise) may contain multiple blocks connected
with `cf.br`/`cf.cond_br` for internal control flow. Terminal blocks must end
with `ecf.yield` or `ecf.throw`.

From `RegionBranchOpInterface`'s perspective:

| From         | Possible successors                                  |
|--------------|------------------------------------------------------|
| Parent       | Body region (entry)                                  |
| Body         | Parent (via `ecf.yield`), any catch/otherwise region (via `ecf.throw`) |
| Catch region | Parent (via `ecf.yield`)                             |
| Otherwise    | Parent (via `ecf.yield`)                             |

## Example

```mlir
ecf.try {
  %val = func.call @SomeFunction() : () -> i32
  func.call @DoWork(%val) : (i32) -> ()
  ecf.yield
} catch @MyException(%e : !hw.struct<code: i32>) {
  %code = hw.struct_extract %e["code"] : !hw.struct<code: i32>
  func.call @HandleError(%code) : (i32) -> ()
  ecf.yield
} otherwise {
  func.call @DefaultHandler() : () -> ()
  ecf.yield
}
```

## Lowering

The primary lowering path converts `ecf` to `cf` by making exception state
explicit:

1. **Exception state**: Introduce a stack-allocated pair of (exception type tag,
   payload pointer) representing the current in-flight exception.
2. **`ecf.throw`**: Store the exception tag and payload, then `cf.br` to a
   dispatch block.
3. **`ecf.try`**: Inline the body. Replace each `ecf.throw` with a branch to a
   generated dispatch block that checks the tag against each catcher's type in
   order, branching to the matching handler or propagating outward.
4. **`ecf.yield`**: `cf.br` to the continuation block after the try.
5. **Cross-function propagation**: Calls within a try body are followed by a
   check of the exception state; if set, branch to the dispatch block. An
   alternative lowering path targeting LLVM can use `llvm.invoke` /
   `llvm.landingpad` instead.
