# Proofs with generated Lean models

`isakit --emit=lean` (or `-o Model.lean`, or `--lean-project=DIR`) writes one
Lean file for the roots of a configuration. The file imports `Isakit`, the
support library in `lean/`, which depends only on the Lean core and `Std`. For
real examples of proofs, see the external repository `isakit/aws-lc-proofs`,
the program proofs in `test/isakit/Inputs/*sum_pair.lean`, and the tests in
`test/Lean`.

## The generated file

```lean
import Isakit

namespace A64

inductive Outcome where
  | Cut_AArch64_TakeException
  | Retired
  | Undecoded
  ...

structure State where
  R : (BitVec 5 → BitVec 64)
  PSTATE : S_PSTATE
  PC : BitVec 64
  ...

def State.Valid (s : State) : Prop := ...

class Env (E : Type) where
  arbitrary : E → (n : Nat) → E × BitVec n
  impdef_Secure_only_implementation : E → Bool
  Mem_64 : E → BitVec 64 → S6 → E × BitVec 64
  Mem_set_64 : E → (value_in : BitVec 64) → (address : BitVec 64) → S6 → E
  ...

structure Result (E : Type) where
  outcome : Outcome
  state : State
  env : E

def ADD_64_addsub_imm {E : Type} [Env E] (s : State) (e : E) (enc : BitVec 32) : Result E := ...

def step {E : Type} [Env E] (s : State) (e : E) (instr : BitVec 32) : Result E := ...
def stepAdvance {E : Type} [Env E] (s : State) (e : E) (instr : BitVec 32) : Result E := ...

end A64
```

* **State** holds every global that some root reads or writes. Arrays such as
  register files are functions, updated with `Isakit.update`. Generated
  structures for specification records are named `S0`, `S1`, and so on.
* **Roots** are straight-line `let` chains with `if` for branches. Each free
  run of the encoding is an `extractLsb'` of `enc`, so fixed bits are already
  constants.
* **Outcome** has a constructor for every way a root ends: `Retired`,
  `Exception_<type>` (with a `payload_<type>` field in `Result`), `Error_<code>`
  for a failed check, `Cut_<name>` for a `noreturn` cut, `Unpinned`, and
  `Undecoded`. The state of a `Result` is meaningful on every outcome, since
  writes before an exception persist.
* **Env** is the environment class. Every cut, implementation choice, and
  `ARBITRARY` value is a method that takes the environment and returns it with
  its results. A theorem quantified over every `Env E` holds for every choice
  the specification allows.
* **step** decodes the instruction against each root's pattern and exclusions,
  in configuration order, and returns `Undecoded` with nothing changed when no
  root matches. **stepAdvance** also advances the PC when the instruction
  retires without branching. A model with no way to tell branches apart, for
  example an AArch64 model in which `Hint_Branch` is cut, has no
  `stepAdvance`. For RISC-V and x86-64 models, whose roots write the PC
  themselves, `stepAdvance` is `step`. On x86-64 the PC is `RIP`, and the
  instruction is a 120-bit window.

## Flat memory

When a model's only cuts are memory reads and writes (`Mem` on AArch64, the
physical accesses and trap cuts of `spec/riscv/user.yaml`, or
`X86::Read_Memory` and `X86::Write_Memory`), it also defines
`memoryEnv : Env Isakit.Memory`, which answers accesses from a byte-addressed
little-endian memory and ignores access descriptors. A theorem about this
instance assumes no access faults. Models with other cuts need an `Env`
instance written by the proof.

## Programs

`isakit --program=FILE.elf --symbol=NAME` selects each distinct instruction of a
function and adds these definitions after `stepAdvance`.

| Name | Meaning |
|---|---|
| `program` | list of offsets and instruction words |
| `fetch o` | the word at offset `o` from the start of the first function |
| `stepi base s e` | fetch at `s.PC - base` and run `stepAdvance`, or `Undecoded` |
| `run base n s e` | run up to `n` instructions, stopping at the first that does not retire |
| `run_add` | splits a run of `n + k` steps into two, for loops |
| `run_mono`, `stepi_exit`, `run_exit` | a run that has stopped stays stopped, and leaving the program stops it |

Each instruction becomes its own root, named `w` plus its hex word on AArch64
and RISC-V (`wf9400002`) or `x` plus its bytes on x86-64 (`x488b07`), so
register numbers and immediates are constants. Functions must be in one
section, and an object file must have no relocations inside the function.

The simp set `isakit_exec` holds the per-program lemmas (`program_length`,
`fetch_<offset>`, `step_<word>`), the `memoryEnv` lemmas, and the generic
lemmas of `Isakit.Exec`. A proof unfolds `run`, `stepi`, and `stepAdvance` with
it, then the roots it reaches.

The generated file does not open `Isakit`, so a proof file that uses
`Memory` unqualified opens it.

```lean
open Isakit

theorem sum_pair_spec (base : BitVec 64) (s : State) (m : Memory)
    (h_pc : s.PC = base) :
    let r := run base 4 s m
    r.outcome = .Retired ∧ r.state.PC = base + 16#64 ∧
    r.env.read (s.R 1#5) 64 =
      m.read (s.R 0#5) 64 + m.read (s.R 0#5 + 8#64) 64 ∧
    ∀ a, 8 ≤ (a - s.R 1#5).toNat → r.env a = m a := by
  subst h_pc
  simp only [run, stepi, stepAdvance, isakit_exec, wf9400002, wf9400403,
    w8b030042, wf9000022, Isakit.update_apply, BitVec.reduceEq, reduceIte,
    true_and]
  refine ⟨?_, fun a h => Memory.write_apply_of_le h⟩
  exact Memory.read_write_same _ _ _ _ (by decide) (by decide)
```

Roots may not take the names of these definitions or of the other generated
declarations, such as `step`, `State`, and `memoryEnv`.

## The Isakit library

| Module | Contents |
|---|---|
| `Isakit.Basic` | `update` with `update_same`, `update_other`, `update_apply`, and `ofList` and `agrees` for tests |
| `Isakit.Memory` | `Memory`, `read`, `write` (widths in bits), `read_write_same`, `read_write_of_disjoint`, `write_apply_of_le`, `read_append` |
| `Isakit.Clmul` | `clmul w a b`, the carry-less product at width `w`, with linearity lemmas and `clmul_eq_foldl` |
| `Isakit.Attr`, `Isakit.Exec` | the `isakit_exec` simp set and its model-independent lemmas |
| `Isakit.Tape` | a test environment that answers cuts from a list of numbers |

`Isakit` imports `Std.Tactic.BVDecide`. A common pattern is to use `bv_decide`
for decode facts and bit extraction, and `simp` with `Isakit.update_apply` for
register files, as in the `ADD` proof of the root `README.md`.

## Practical notes

* Keep models small. Fix encoding bits you do not need, pin state you do not
  vary, and cut functions whose behavior the proof should abstract.
* `--lean-tests=N` adds `#guard` checks against the interpreter, which helps
  when a model behaves unexpectedly.
* A model raises `maxRecDepth` and turns off the unused-variable linter, since
  it keeps every value of the static IR.
* Residual loops with dynamic conditions are not supported, so instructions
  that need them fail to specialize.
