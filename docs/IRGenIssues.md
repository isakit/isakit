# IRGen: Remaining Issues for the AArch64 Spec

## Summary

When compiling the AArch64 spec base files (`shared_pseudocode.asl`,
`sysregs.asl`, `features.asl`, etc.) through IRGen, the output contains
2448 functions and 1127 globals. Of these, 20 functions fail MLIR
verification. The stdlib (63 functions) compiles with zero verification
errors.

## Verification Errors (20 total)

### 1. Record field ordering in `hw.struct_create` (18 errors)

**Affected fields**: `statuscode` (7), `wptype` (6), `paspace` (2),
`acctype` (1), `gpi` (1), `istable` (1).

**Symptom**: The `hw.struct_create` op receives operands in an order that
does not match the struct type's field order.

```
%x = "hw.struct_create"(%v0, %v1, %v2, %v3)
    : (i1, i3, i5, i64) -> !hw.struct<statuscode: i5, extflag: i1, ...>
```

Here `v0` is `i1` but the first field `statuscode` expects `i5`. The
values are correct but in the wrong position.

**Root cause**: `convertRecord` iterates the struct type's canonical field
order and looks up each field by name in the ASL record literal. This
works for simple records, but the AArch64 spec uses record subtypes
declared with `with` (e.g., `type FaultRecord subtypes ... with { ... }`),
which can reorder fields relative to the parent type. When the ASL record
literal uses the subtype's field order, the lookup by name in
`convertRecord` matches the wrong field because the subtype may have
reordered or interleaved fields from the parent and the extension.

The actual bug is that `convertType(TRecord)` builds the struct type with
fields in the ASL declaration order, but the record literal's field list
uses a different order (the order in which fields appear in the `with`
extension). The name-based lookup in `convertRecord` should resolve this,
but it appears to fail for certain complex nested record types.

**Fix**: Debug the specific record type declarations (`FaultRecord`,
`AccessDescriptor`, `WatchpointInfo`, etc.) to determine why
`convertRecord`'s name-based field lookup produces the wrong ordering.
Possible causes:
- The struct type and record literal use different names for the same
  logical field (unlikely -- aslref resolves names).
- The `convertRecord` field name comparison is case-sensitive but the
  AST uses different casing (unlikely).
- The struct type's field order differs from what `convertType` produces
  because the type was registered via a `TNamed` reference that resolved
  to a different field order than the record literal's `TRecord`.

### 2. Type mismatch in `hw.struct_inject` (1 error)

**Affected struct**: `PSTATE` (a struct with 34 fields including
`SS: i1`).

**Symptom**: An `hw.struct_inject` at field index 22 (`SS`) receives a
`!dyn.bits` value but the field type is `i1`.

```
%new = "hw.struct_inject"(%old, %val) <{fieldIndex = 22}>
    : (!hw.struct<..., SS: i1, ...>, !dyn.bits) -> ...
```

**Root cause**: The value being injected comes from a parameterized
function that returns `!dyn.bits`, but the struct field is `i1` (a
statically-known 1-bit value). The `coerceValue` call in
`convertAssign(LESetField)` should convert `!dyn.bits` to `i1` via
`dyn.to_static`, but the coercion only triggers for direct
`LESetField` assignments. This error likely comes from a more complex
l-expression chain where the coercion is bypassed.

**Fix**: Ensure `coerceValue` is applied at all struct field injection
points, including those in `LESetCollectionFields` and nested
l-expression chains.

### 3. Array element type mismatch in `var.local` (1 error)

**Symptom**: A `var.local` has init type `!hw.array<2xi32>` but the ref
inner type is `!hw.array<2x!dyn.bits>`.

**Root cause**: The variable's declared type is `array[[2]] of bits(N)`
where `N` is a type parameter, so the element type is `!dyn.bits`. The
initializer is an array literal with static `i32` elements. The
`coerceValue` function handles struct and scalar coercions but does not
recursively coerce array element types.

**Fix**: Extend `coerceValue` to handle `hw::ArrayType`: if the source
is `!hw.array<N x iM>` and the target is `!hw.array<N x !dyn.bits>` (or
vice versa), extract each element, coerce it, and rebuild the array.

## Skipped Functions

Some functions from the AST do not appear in the MLIR output because
their body conversion failed internally. The failure is consumed and the
`func.func` op is erased to avoid producing invalid IR. The skipped
functions are those that use ASL constructs not yet fully supported in
IRGen:

- **Case statements** (`case ... of when ...`): Not implemented. The AST
  represents these as nested `SCond` chains, which should work, but
  certain patterns with complex pattern matching in case arms may fail.

- **Unsupported l-expression patterns**: Some complex l-expression chains
  (e.g., multi-slice assignment on dynamically-indexed arrays) hit the
  "unsupported slice assignment" warning path and produce incomplete IR
  that fails verification, causing the function to be erased.

- **String operations**: Functions using string types or string
  concatenation (`STR_CONCAT`) fail because string types are unsupported.

- **Type resolution failures**: Some functions reference types that failed
  to register (e.g., types involving parameterized array lengths that
  cannot be statically evaluated), causing the function signature to be
  absent from `funcSignatures` and the function to be silently skipped.

## Static Bitvector Width Cap

`convertType(TBits)` caps static bitvector widths at 32768 bits. Any
`bits(N)` where N is a literal integer greater than 32768 is treated as
`!dyn.bits` instead of `iN`. This avoids an MLIR assertion failure in
`IntegerType::get` which has a maximum width of 16,777,215 bits. The cap
is conservative -- MLIR supports much larger widths, but bitvectors wider
than 4096 bits are rare in practice and benefit from dynamic
representation anyway. The cap could be raised or removed if needed.

## Not Yet Implemented

The following ASL features are recognized but emit warnings or produce
placeholder IR:

- **`assert` statements**: Emit a warning and are skipped.
- **`print` statements**: Emit a warning and are skipped.
- **`unreachable` statements**: Emit a warning and are skipped.
- **`case` statements**: Lowered by aslref into `SCond` chains, but
  complex patterns with `where` guards are not tested.
- **Instruction files**: Individual instruction `.asl` files from
  `aarch64-asl/extracted/instructions/` are not yet tested with IRGen.
