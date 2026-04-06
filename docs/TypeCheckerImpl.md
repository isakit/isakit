# Type Checker Implementation Plan

This document describes a staged plan for implementing a complete ASL1 type
checker in ASLKit, replacing the current minimal type annotation pass with full
type validation per the DDI0626 specification.

## Current State

The existing Sema pass (`lib/Sema/Sema.cpp`, ~800 lines) performs type
*annotation* — it propagates types through the AST so downstream passes know
the type of every expression. It does not validate type compatibility, enforce
constraints, resolve overloads correctly, or report type errors beyond missing
identifiers.

Phase 1 (type algebra) is complete. The type algebra foundation
(`lib/Sema/TypeAlgebra.cpp`, ~370 lines) provides constraint domain operations
and type relation predicates. `TyInfo` now carries integer constraints and the
`Env` tracks a subtype hierarchy. `resolveType` preserves integer constraints
and bitvector widths via `tryEvalConstant`.

The implementation builds on the existing two-phase architecture (build global
env, then check bodies) and grows it in place. The method structure
(`annotateExpr`, `checkStmt`, etc.) and the `Env` scope stack are retained.

## Target

A type checker that:
1. Accepts all valid AArch64 ISA spec code (`isa/extracted/*.asl` + overrides).
2. Rejects ill-typed programs with source-located diagnostics.
3. Matches the accept/reject behavior of `aslref` on the reference test suite.

Only V0 semantics are targeted. V1 is experimental, pre-alpha, and not used by
the ISA spec.

## Reference Materials

- **ASL1 Specification (DDI0626)**: `docs/asl/` — formal typing rules,
  type satisfaction, constraint semantics, operator type tables.
- **Reference implementation**: `reference/herdtools7/asllib/` — complete
  OCaml type checker by Arm.
  - `Typing.ml` (4,416 lines): core type checker, expression/statement
    annotation, function signature handling, overload resolution.
  - `types.ml` (692 lines): type algebra — subtype relations, domain
    operations, lowest common ancestor.
  - `StaticOperations.ml` (441 lines): constraint arithmetic on integer
    domains (add, sub, mul, div, pow, mod, shl, shr).
  - `ASTUtils.ml` (974 lines): AST traversal and transformation utilities.
  - `StaticEnv.ml` (284 lines): static environment (symbol tables, scope).
  - `StaticModel.ml` (279 lines): symbolic expression evaluation and
    normalization. Provides `reduce_to_z_opt` (evaluate to concrete integer),
    `equal_in_env` (symbolic equality), and `try_normalize` (simplify
    expressions).
  - `StaticInterpreter.ml` (70 lines): interprets static expressions in
    the environment.
- **Reference test suite**: `reference/herdtools7/asllib/tests/`
  - `ASLTypingReference.t/`: 309 `.asl` files, each targeting a specific
    typing rule. Mix of positive (should accept) and negative (should reject
    with a specific error).
  - `bad-types.t`: negative tests for type declarations (duplicate fields,
    overlapping bitfields, empty enumerations).
  - `ConstraintBinops.ml`: unit tests for constraint domain arithmetic.
  - Additional test suites: `collections.t`, `control-flow.t`, `lca.t`,
    `overriding.t`, `recursive.t`, etc.

## Phase 1: Type Algebra [DONE]

Foundation that all later phases depend on. Analogous to `types.ml` +
`StaticOperations.ml` in the reference (~1,100 lines OCaml).

### Implemented

- `IntConstraint` (exact and range), `ConstraintKind` (Unconstrained,
  WellConstrained, PendingConstrained, Parameterized) added to `TypeInfo.h`.
- Constraint domain operations: `normalizeConstraints`, `constraintSubset`,
  `constraintUnion`, `constraintIntersect`.
- Constraint arithmetic via extremities approach for all 8 binary operations
  (ADD, SUB, MUL, DIV, DIVRM, MOD, SHL, SHR) plus POW.
- Type relation predicates: `subtypeSatisfies`, `typeSatisfies`, `typeEqual`,
  `lowestCommonAncestor`.
- Subtype hierarchy in `Env` (addSubtype, isSubtypeOf, commonSupertype with
  cycle protection).
- `tryEvalConstant` for static evaluation of literal expressions.
- `resolveType` preserves integer constraints and uses `tryEvalConstant` for
  bitvector widths.
- Parser stores subtype names from `type X subtypes Y` declarations.

### Known Limitations (resolved in Phase 5)

Phase 1 operates on concrete `int64_t` constraint values. The reference
implementation works with symbolic expressions and uses over/under
approximation when static evaluation fails. This means:

- Parameter-dependent constraints like `integer{0..N}` fall back to
  unconstrained. Resolved in Phase 5 (symbolic evaluation).
- No precision tracking (`Precision_Full` vs `Precision_Lost`). Resolved in
  Phase 5.
- No constraint refinement/filtering (RHS filtering for div-by-zero, sign
  refinement). Wired in during Phase 2, full implementation in Phase 5.
- No interval explosion (expanding small ranges into discrete values for
  precise constraint arithmetic). Resolved in Phase 5.
- No bitfield representation in `TyInfo`. Resolved in Phase 2.

### Tests

- Port `SubtypeSatisfaction*.asl` and `TypeSatisfaction*.asl` from the
  reference (positive and negative cases).
- Port `ConstraintBinops.ml` as unit tests for domain arithmetic — test each
  operation on domain pairs with known expected results. This is the most
  critical unit-testable piece.
- Port `lca.t` tests for lowest common ancestor.
- Write targeted tests: `integer{2,4}` satisfies `integer{0..8}`, does not
  satisfy `integer{1,3}`.

## Phase 2: Expression Checking

Extend the existing `annotateExpr` methods to validate operand types, not just
propagate result types. Analogous to the expression annotation section of
`Typing.ml` (~400 lines).

### 2.1 Operator Type Validation

Each binary/unary operator has specific type requirements from the spec:

- Relational ops (`==`, `!=`, `<`, etc.): both operands same type, must be
  integer/real/bitvector/boolean/enum/string
- Boolean ops (`&&`, `||`, `==>`): both operands boolean
- Bitwise ops (`AND`, `OR`, `XOR`): both operands same-width bitvector
- Arithmetic (`+`, `-`, `*`): both operands integer or both real
- Concat (`::`): both bitvectors, result width is sum
- Shifts (`<<`, `>>`): LHS integer/bitvector, RHS integer

Currently `annotateBinop` returns a result type but never checks that operands
are valid. Add validation calls before computing the result type.

Wire `constraintBinop` into expression annotation so that arithmetic on
constrained integers produces correctly constrained result types. Add
constraint refinement (filter invalid RHS values for DIV/MOD/shifts) at this
point. Reference: `StaticOperations.ml` `binop_filter_rhs`,
`refine_constraint_by_sign`.

### 2.2 Bitfield Representation and Validation

Add bitfield data to `TyInfo` for bitvector types. A bitfield is a named
slice (field name + slice range) that may be nested or typed.

- Slice indices must be integers
- Slice bounds must be within the bitvector width (when statically known)
- Bitfield access: resolve field name against the type's bitfield layout,
  return the field's type
- Reject overlapping or out-of-range bitfield definitions

Reference: `AnnotateSlices` rule in `Typing.ml`, `bitfield-alignment.t`,
`bitfields_included` in `types.ml`.

### 2.3 Cast Validation

- `expr as type`: check that the cast is valid (e.g., integer to constrained
  integer, bitvector width change)
- `expr as {constraints}`: check constraints are well-formed

### 2.4 Pattern and Set Membership

- `x IN {a, b, c}`: elements must be type-compatible with `x`
- `x IN {lo..hi}`: bounds must be same type as `x`
- Mask patterns: bitvector operand required

### Tests

- Port `BinopLiterals.*.asl` tests (integer relational, bitvector ops).
- Write negative tests: boolean in arithmetic, mismatched bitvector widths in
  XOR, integer used as condition.
- Port `AnnotateSlices.bad*.asl`, `TBits.bad.asl`.
- Port `AnnotateSymbolicallyEvaluableExpr.asl`.

## Phase 3: Statement and Control Flow Checking

Extend `checkStmt` methods to validate types and enforce control flow rules.
Analogous to the statement annotation section of `Typing.ml` (~580 lines).

### 3.1 Assignment Type Checking

- RHS type must satisfy LHS type
- LHS must be mutable (`var`, not `let`/`constant`)
- V0 implicit declaration: first assignment to undeclared variable creates a
  `var` with the RHS type

Reference: `Typing.ml` lines 2860-2900 (V0 assignment handling).

### 3.2 Declaration Type Checking

- If both type annotation and initializer are present, initializer type must
  satisfy the declared type
- `let` bindings: remember the expression for symbolic evaluation (needed for
  width expressions like `let N = 4; var x: bits(N)`)
- Tuple destructuring: element count must match

### 3.3 Return Type Checking

- Return expression type must satisfy the function's declared return type
- Procedures must not return values; functions must return values

### 3.4 Control Flow Completeness

- Every function with a return type must return on all paths
- Detect unreachable code after unconditional return/throw
- Case statement: verify exhaustiveness (all enum values covered, or
  `otherwise` present)

Reference: `ControlFlowAnalysis` module in `Typing.ml` lines 3590-3670.

### 3.5 Loop and Exception Typing

- For-loop: iterator variable is integer, bounds are integers
- While/repeat: condition is boolean
- Try/catch: catch type must be an exception type
- Throw: expression must be an exception type

### Tests

- Port `CheckControlFlow.bad*.asl` (missing return paths).
- Port `ShouldRememberImmutableExpression.bad.asl` (let reassignment).
- Port `AnnotateReturnType.bad.asl`, `AnnotateRetTy.bad.asl`.
- Write assignment compatibility tests: reject `integer` assigned to
  `bits(32)` variable.
- Write implicit declaration tests (V0): verify first assignment creates
  correct type.

## Phase 4: Declarations and Overloading

Handle function-level concerns: overload resolution, getter/setter
consistency, side-effect tracking. Analogous to the function annotation and
global declaration sections of `Typing.ml` (~600 lines).

### 4.1 Function Overload Resolution

V0 uses implicit parameter inference:

- Extract implicit type parameters from how they appear in argument types
  (e.g., `N` appearing in `bits(N)` is inferred from the caller's bitvector
  width)
- Match candidates by argument count and type compatibility
- Reject ambiguous overloads

Reference: `Typing.ml` `annotate_call_v0` (lines 1700-1815),
`deduce_eqs` (lines 236-250).

### 4.2 Getter/Setter Consistency

V0 desugars identifier access and assignment to getter/setter calls:

- Reading `MyReg` may resolve to a getter function call
- Assigning `MyReg = val` may resolve to a setter call
- Setters must have a matching getter declared first
- Setter's value parameter type must match getter's return type

Reference: `Typing.ml` lines 3799-3870, declaration ordering at line 4204.

### 4.3 Type Declaration Validation

- Bitfield alignment: fields must not overlap, must fit within the declared
  width
- Record/exception: no duplicate field names
- Enumeration: at least one value, no duplicate values
- Subtype declarations: subtype must be structurally compatible with supertype

Reference: `bitfield-alignment.t`, `bad-types.t`.

### 4.4 Side-Effect Tracking

- Track which functions are pure, readonly, or have side effects
- Enforce purity: pure functions cannot call impure functions or access
  mutable state
- V0: infer purity when not explicitly declared

Reference: `Typing.ml` `infer_v0_purity_qualifier` (line 3774).

### 4.5 Mutually Recursive Declarations

- Detect and handle mutually recursive type and function declarations
- Ensure recursive functions have a `recurse_limit` annotation

### Tests

- Port `AddNewFunc.bad*.asl` (conflicting overloads).
- Port `SCall.bad.asl` (procedure/function mismatch).
- Port `TypeCheckMutuallyRec.bad*.asl`.
- Port `CheckParamDecls.bad.asl`.
- Port `bad-types.t` (bitfield overlap, duplicate fields, empty enum).
- Port `overriding.t`.

## Phase 5: Symbolic Evaluation and Precision

Make the type algebra work with symbolic expressions, matching the reference
implementation's ability to reason about parameter-dependent types. This phase
upgrades the concrete `int64_t` constraint system from Phase 1 into one that
handles the full range of ASL constraint expressions.

Analogous to `StaticModel.ml` (279 lines) + `StaticInterpreter.ml` (70 lines)
+ the `Domain` module in `types.ml` (lines 136-415).

### 5.1 Static Expression Evaluator

Extend `tryEvalConstant` into a full static model that can:

- Look up `let`/`constant` bindings in the environment and substitute their
  values (e.g., `let N = 4` makes `N` evaluable)
- Evaluate arithmetic on known values through variable references
- Determine symbolic equality of two expressions (`N*2 == 2*N`)
- Normalize expressions to a canonical form for comparison

This is the `StaticModel.reduce_to_z_opt` / `equal_in_env` /
`try_normalize` equivalent. Required for:

- Bitvector width comparison: `bits(N)` == `bits(N)` when N is a parameter
- Constraint evaluation: `integer{0..N-1}` where N is a let-bound constant
- Overload resolution: matching `bits(N)` argument to `bits(M)` parameter

Reference: `StaticModel.ml` full file.

### 5.2 Symbolic Constraint Domains

Extend the constraint domain representation to handle symbolic constraints
that can't be evaluated to concrete values:

- `ConstrainedDom` variant alongside the existing concrete `IntConstraint`
  intervals (mirrors `types.ml` `symdom` type: `Finite` vs `ConstrainedDom`)
- Over-approximation: compute a concrete superset of a symbolic domain
  (for subset checking where the superset is concrete)
- Under-approximation: compute a concrete subset of a symbolic domain
  (for subset checking where the subset is concrete)
- Conservative subset test: if over-approximation of A is a subset of
  under-approximation of B, then A is a subset of B

Reference: `types.ml` `StaticApprox` module (lines 213-344),
`symdom_subset` (lines 351-370), `symdom_subset_unions` (lines 400-413).

### 5.3 Precision Tracking

Track whether constraint computations are exact or approximate:

- `PrecisionFull`: all constraints are exact
- `PrecisionLost`: some constraints were over-approximated

Thread precision through constraint arithmetic and type operations. Report
precision loss as warnings when it affects type checking decisions.

Reference: `StaticOperations.ml` `annotate_constraint_binop` (lines
391-440), `types.ml` `precision_join`.

### 5.4 Interval Explosion

For small constraint ranges, expand to discrete values before applying
non-monotonic operations (MUL, DIV, etc.) to get exact results instead of
bounding ranges:

- If `|range| <= 2^14`, explode to individual values
- If result set `<= 2^17`, keep exploded form; otherwise register precision
  loss and fall back to ranges
- Merge back to ranges after computation via `simplify_static_constraints`

Reference: `StaticOperations.ml` `explode_intervals` (lines 357-388),
`max_constraint_size` / `max_exploded_interval_size` constants.

### 5.5 Constraint Refinement and Filtering

Pre-filter constraint operands before arithmetic to avoid invalid operations:

- `binop_filter_rhs`: for DIV/DIVRM, filter out zero from RHS constraints;
  for SHL/SHR, filter out negative values
- `refine_constraint_by_sign`: restrict constraints to positive/negative
  subsets based on operation requirements
- `filter_reduce_constraint_div`: simplify division by literal constants
  (e.g., `{0..15} DIV 4` can be reduced to `{0..3}`)

Reference: `StaticOperations.ml` lines 134-297.

### Tests

- Run the full reference test suite (`ASLTypingReference.t/`) via differential
  testing against `aslref`. All 309 tests should match, including tests that
  involve symbolic constraints and parameter-dependent types.
- Port `constraint-size-limits.t` for precision loss and explosion handling.
- Write tests with let-bound width parameters:
  ```
  func f(N: integer)
    let M = N * 2;
    var x: bits(M);
    var y: bits(N);
    // x :: y should have width M + N = 3*N
  ```
- Test symbolic equality: `bits(A+B)` == `bits(B+A)`.

## Integration Testing

These tests span all phases and should be run continuously from Phase 1 onward.

### ISA Spec Acceptance

Run the type checker on the full AArch64 ISA spec:

```
build/bin/aslkit --sema isa/extracted/*.asl isa/overrides/*.asl
```

A correct type checker must accept all of this without errors. Track the
failure count as a metric — it should decrease monotonically as phases are
completed.

### Differential Testing Against aslref

For any `.asl` file, run both `aslref` and the ASLKit type checker and compare
accept/reject decisions:

```sh
for f in reference/herdtools7/asllib/tests/ASLTypingReference.t/*.asl; do
    aslref_result=$(aslref --no-exec "$f" 2>&1; echo $?)
    aslkit_result=$(asl-parse --sema "$f" 2>&1; echo $?)
    if [ "$aslref_result" != "$aslkit_result" ]; then
        echo "MISMATCH: $f"
    fi
done
```

This catches disagreements without manually specifying expected behavior for
each test.

### Test Infrastructure

Tests use `lit` (already set up for MLIR dialect tests in `test/`). Each test
is a standalone `.asl` file with `RUN` lines:

```asl
// RUN: asl-parse --sema %s
// Positive test: should type-check without errors

func foo(x: integer) => integer
    return x + 1;
```

```asl
// RUN: not asl-parse --sema %s 2>&1 | FileCheck %s
// CHECK: type error: a subtype of bits(32) was expected

func bar()
    var x: bits(32) = 42;  // integer does not satisfy bits(32)
```

## Estimated Scope

| Phase | New/modified C++ lines | Key risk |
|-------|----------------------|----------|
| 1. Type algebra [DONE] | ~370 | Constraint solver precision |
| 2. Expression checking | 600-900 | Bitfield representation |
| 3. Statement/control flow | 400-600 | V0 implicit declarations |
| 4. Declarations/overloading | 500-800 | V0 parameter inference |
| 5. Symbolic evaluation | 400-600 | Expression normalization |
| **Total** | **2,300-3,300** | |

The phases are ordered by dependency: each builds on the previous. Phase 1 is
the foundation — nothing else works without type satisfaction and constraint
domains. Phases 2-4 proceed in order. Phase 5 can be interleaved with
Phases 2-4 as needed (e.g., symbolic evaluation for let-bound widths is
needed by Phase 3.2, and overload resolution in Phase 4.1 requires the full
static model).

### Phase Dependency Graph

```
Phase 1 (type algebra) [DONE]
  |
  +---> Phase 2 (expression checking)
  |       |
  |       +---> Phase 3 (statements / control flow)
  |               |
  |               +---> Phase 4 (declarations / overloading)
  |
  +---> Phase 5 (symbolic evaluation)
          |
          +---> Phase 2.2 (bitfield width validation needs symbolic eval)
          +---> Phase 3.2 (let-bound widths need symbolic eval)
          +---> Phase 4.1 (overload resolution needs symbolic eval)
```

Phase 5 is shown as a parallel track because its pieces are needed
incrementally by Phases 2-4. In practice, a minimal static evaluator
(variable lookup + simple arithmetic) should be built early in Phase 2 and
extended to full symbolic normalization by Phase 4.
