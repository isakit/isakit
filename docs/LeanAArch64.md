# Formally Verified AArch64 Semantics in Lean

## Overview

The goal is to produce a **machine-checked Lean model of the AArch64 architecture**
derived from Arm's official ASL1 specification. The model is verified correct by
construction: an untrusted compiler translates ASL to Lean, and for each compiled
function, a proof is generated and checked by the Lean kernel that the output
faithfully represents the original ASL semantics.

The result is a trusted oracle for AArch64 behavior that can serve as the
foundation for:

- Formal verification of user-level and kernel code
- JIT compiler verification and generation
- Dynamic binary translation correctness proofs
- Hardware (RTL) refinement proofs

## Architecture

```
                    +---------------+
   ASL XML -------> |  asl-extract  |  (Go, untrusted)
                    +-------+-------+
                            | .asl files
                    +-------v-------+
                    |   asl-parse   |  (Rust, untrusted)
                    +-------+-------+
                            | AST
                    +-------v-------+
                    |  asl-to-lean  |  (Rust, untrusted)
                    +-------+-------+
                            |
               +------------+------------+
               v            v            v
         shallow.lean   deep.lean   proofs.lean
         (generated,    (generated,  (generated,
          untrusted)     untrusted)   untrusted)
               |            |            |
               +------------+------------+
                            |
                            v
                    +---------------+
                    |  Lean kernel  |  <-- TRUSTED
                    +-------+-------+
                            |
                    checks against
                            |
                    +-------v--------+
                    | ASL foundation |  (hand-written, TRUSTED)
                    |                |
                    |  - AST types   |
                    |  - eval        |
                    |  - primitives  |
                    |  - state model |
                    +----------------+
```

The hand-written Lean foundation defines what ASL *means*. The generated
code is checked by the Lean kernel against this foundation. Everything
above the Lean kernel and outside the foundation is untrusted. If the
proofs check, the shallow Lean functions faithfully represent the ASL
spec, regardless of bugs in the compiler or proof generator.

## Trusted Computing Base

The only hand-written, audited code beyond the Lean kernel itself:

| Component | Description | Est. size |
|---|---|---|
| ASL AST types | Inductive types mirroring DDI0626 Ch 7 | ~200 lines |
| `eval` function | Evaluator implementing DDI0626 Ch 9 dynamic semantics | ~500-1000 lines |
| Standard library | Trusted definitions of ~50 core primitives (`AddWithCarry`, `ZeroExtend`, `Mem`, etc.) | ~500 lines |
| State model | `BitVec`-based architectural state (registers, memory, PSTATE) | ~200 lines |
| **Total** | | **~1500-2000 lines** |

These are audited against the DDI0626 ASL Reference. Mathlib's `BitVec n`, `Int`,
and `Rat` types are also in the TCB but maintained by the Lean/Mathlib community.

## How Verification Works

### Two Representations

For each ASL function, the untrusted compiler generates two Lean representations:

**Deep embedding** -- the ASL abstract syntax tree as a Lean term of the
hand-written `Expr`/`Stmt` inductive types, evaluated by the trusted `eval`:

```lean
def ast_AddImm : Stmt :=
  .return_ (.binop .add (.var "x") (.var "y"))
```

**Shallow embedding** -- a native Lean function that computes directly:

```lean
def AddImm (x y : BitVec 32) : BitVec 32 := x + y
```

### Translation Validation

The compiler also generates a proof that the two agree:

```lean
theorem AddImm_correct (x y : BitVec 32) :
    eval env ast_AddImm [.bv 32 x, .bv 32 y]
    = .ok (.bv 32 (AddImm x y)) := by
  unfold eval ast_AddImm AddImm
  simp [evalBinop, evalAdd]
```

The proof works by unfolding `eval` on the concrete AST (which reduces
step-by-step by the trusted evaluation rules) and showing it equals the
shallow function. Lean's kernel checks the proof. If the shallow function
has a bug, the proof fails to check.

### Shared Pseudocode

For the ~50 core shared pseudocode functions (e.g., `AddWithCarry`), a
one-time equivalence lemma is proved between the hand-written Lean primitive
and the eval of its ASL body:

```lean
theorem addWithCarry_equiv (n : Nat) (x y : BitVec n) (c : BitVec 1) :
    eval env ast_AddWithCarry [.bv n x, .bv n y, .bv 1 c]
    = .ok (.tuple [.bv n (addWithCarry x y c).1,
                   .bv 4 (addWithCarry x y c).2]) := by ...
```

Instruction-level proofs rewrite with these lemmas rather than inlining the
full call tree, keeping proofs manageable.

## Key Design Challenges

**Dependent types.** ASL's `bits(N)` where `N` is a runtime value (e.g.,
`32 << UInt(sf)`) maps to Lean's `BitVec n` with dependent `n`. The compiler
must propagate size proofs through the translation.

**Non-determinism.** ASL's `ARBITRARY : bits(N)` and `UNKNOWN` values model
implementation-defined behavior. Modeled via universal quantification (the
compiled code is correct for all possible non-deterministic choices) or a
choice monad.

**Accessors.** ASL accessors like `SP{64}()` serve as both lvalues and rvalues
with implicit state threading. Mapped to getter/setter pairs on the Lean
state type.

**Floating point.** FP semantics are complex and comprise ~800 instructions.
These can be axiomatized initially and verified incrementally.

**Proof scalability.** For large instructions (60+ lines of ASL with loops
and branches), tactic-based proofs may be slow. May require custom Lean
automation or proof-by-reflection techniques.

## Project Phases

### Phase 1: Parser + Unverified Lean Backend (~3 months)

- Rust ASL lexer and parser (based on DDI0626 grammar)
- ASL-to-Lean shallow embedding compiler
- Lean `BitVec`/state infrastructure
- Result: executable Lean model of AArch64, usable for proofs but with a trusted compiler

### Phase 2: Lean Verification Foundation (~3-4 months)

- Hand-written ASL AST inductive types in Lean
- Hand-written `eval` function, audited against DDI0626 Ch 9
- Trusted definitions of ~50 core standard library primitives
- Testing `eval` against the reference interpreter for confidence

### Phase 3: Translation Validation (~4-5 months)

- Proof generator for straight-line code, conditionals, and loops
- Equivalence lemmas for shared pseudocode primitives
- Integration: getting proofs to check for real AArch64 instructions
- Result: verified compilation for a core instruction subset

### Phase 4: Coverage (ongoing)

| Instruction class | Est. effort | Count |
|---|---|---|
| Core integer/logic | 2-3 weeks | ~200 |
| Load/store | 3-4 weeks | ~300 |
| SIMD/FP | 2-3 months | ~800 |
| SVE/SME | 2-3 months | ~700 |
| System/exception/MMU | 2-3 months | ~100 |

Total estimated timeline: **12-14 months** to verified integer + load/store
coverage (sufficient for kernel/user verification), **18-24 months** for
full ISA coverage including FP/SIMD.

## Input Data

- `isa/a64/` -- AArch64 ISA XML spec (~2300 instruction files + shared pseudocode)
- `isa/sysreg/` -- System register XML spec (~1900 register definitions)
- `docs/DDI0626-ASLReference.pdf` -- Formal ASL1 language definition (1100+ pages)
- `docs/ASL_readers_guide.pdf` -- Informal ASL1 guide
- `reference/herdtools7/` -- Arm's OCaml reference implementation
- `reference/asl-interpreter/` -- Older ASL interpreter for reference

## References

- DDI0626: ASL Reference (formal language definition with inference rules)
- ARM DDI 0487: Arm Architecture Reference Manual (A-profile)
- herdtools7: https://github.com/herd/herdtools7 (Arm's ASL reference implementation)
- Lean 4: https://lean-lang.org
- Mathlib BitVec: https://leanprover-community.github.io/mathlib4_docs/Init/Data/BitVec/Basic.html
