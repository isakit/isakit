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

* **State** holds every global that some root reads or writes, or exactly the
  globals that the configuration declares (see [Shared state](#shared-state)).
  Arrays such as register files are functions, updated with `Isakit.update`. A
  user-mode state that holds the registers of a calling convention, none of
  them pinned, has the instance `registers` of `Isakit.AArch64.Registers` or
  `Isakit.X86.Registers`. Generated structures for specification records are
  named `S0`, `S1`, and so on.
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

When a model's only cuts are memory reads and writes (`Mem` and the exception
entry `AArch64_TakeException` on AArch64, the physical accesses and trap cuts
of `spec/riscv/user.yaml`, or `X86::Read_Memory` and `X86::Write_Memory`), it
also defines `memoryEnv : Env Isakit.MemEnv`. Models with other cuts need an
`Env` instance written by the proof. An `Isakit.MemEnv` has these fields.

| Field | Contents |
|---|---|
| `mem` | an `Isakit.Memory`, the byte-addressed little-endian memory that answers accesses, without their access descriptors |
| `readable`, `writable` | the addresses that the program may read and write |
| `safe` | whether every access so far was to addresses that the program may access |
| `choices` | the numbers that decide the `ARBITRARY` values and undefined flags to come |

An access outside the readable or writable addresses does not stop the run,
and makes `safe` false. A theorem that proves `safe` of the final environment
shows that the program accesses only what its hypotheses allow, and one that
leaves `safe` out says nothing about it. The instance models no access faults.
Every value of a choice comes from some `choices`, so a theorem about every
`MemEnv` holds for every value the specification allows, except for an
`ARBITRARY` integer without a range, which the specializer takes as zero.
`MemEnv.ofMemory m` is an environment for running a model on concrete inputs.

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
| `code base` | the program as `Isakit.Code`, when the model has `memoryEnv` (see [Proofs.md](Proofs.md#program-logic)) |
| `code_run` | instructions that retire start a run of `code` |
| `fetch_none`, `code_none` | the program and `code` have no instruction outside the bytes of the program |

Each instruction becomes its own root, named `w` plus its hex word on AArch64
and RISC-V (`wf9400002`) or `x` plus its bytes on x86-64 (`x488b07`), so
register numbers and immediates are constants. Functions must be in one
section.

A function of an AArch64 or x86-64 object file may refer to symbols that a linker
resolves. Its model then holds for all addresses of the symbols, and has these
definitions too:

| Name | Meaning |
|---|---|
| `Symbols` | the address that the linker uses for each symbol, and as `got_<symbol>` the address of its entry in the global offset table |
| `Linked base sym` | the conditions under which a linker can write the symbols into the program at `base`, such as the range of a branch |
| `link base sym o w` | the instruction `w` at offset `o` with the values of the symbols in its fields |

`stepi`, `run`, and `code` take `sym` after `base`. A character of a symbol that a
Lean name does not have becomes `_`, so `.rodata` is `_rodata`. The model has the
instructions of the object file with the values of the symbols, so it does not
describe a file in which the linker replaced some. Link with `--no-relax`, without
veneers, and define every symbol, since a linker replaces a call of an undefined weak
symbol. The address of a function in a shared library is that of its entry in the
procedure linkage table. An offset in a mergeable section is a symbol of its own,
such as `_rodata_str1_1_0x6`, as a linker moves each string or constant, and a proof
that needs the distance of two assumes it. Other relocations, such as those of
thread-local storage, need a linked file, as do RISC-V and the SMT-LIB relation.

A program of more than 16 instructions is a list of parts `program_<n>`, and
its `fetch` and `step` choose among definitions `fetch_node_<path>` and
`step_node_<path>`, so that looking up an instruction does not compare it with
every other.

The simp set `isakit_exec` holds the per-program lemmas (`program_length`,
`fetch_<offset>`, `step_<word>`), the `memoryEnv` lemmas, and the generic
lemmas of `Isakit.Exec` and `Isakit.MemEnv`. A proof unfolds `run`, `stepi`,
and `stepAdvance` with it, then the roots it reaches.

The instructions come from `program`, not from the memory of the environment,
so a write over them does not change what runs. The generated file does not
open `Isakit`, so a proof file that uses `MemEnv` unqualified opens it.

```lean
open Isakit

theorem sum_pair_spec (base : BitVec 64) (s : State) (e : MemEnv)
    (h_pc : s.PC = base) (h_safe : e.safe)
    (h_read : Covers e.readable (s.R 0#5) 16)
    (h_write : Covers e.writable (s.R 1#5) 8) :
    let r := run base 4 s e
    r.outcome = .Retired ∧ r.state.PC = base + 16#64 ∧
    r.env.mem.read (s.R 1#5) 64 =
      e.mem.read (s.R 0#5) 64 + e.mem.read (s.R 0#5 + 8#64) 64 ∧
    (∀ a, 8 ≤ (a - s.R 1#5).toNat → r.env.mem a = e.mem a) ∧
    r.env.safe := by
  subst h_pc
  simp only [run, stepi, stepAdvance, isakit_exec, wf9400002, wf9400403,
    w8b030042, wf9000022, true_and]
  refine ⟨?_, fun a h => Memory.write_apply_of_le h,
    ⟨⟨h_safe, h_read.part (by bv_omega)⟩, h_read.part (by bv_omega)⟩, h_write⟩
  exact Memory.read_write_same _ _ _ _ (by decide) (by decide)
```

Roots may not take the names of these definitions or of the other generated
declarations, such as `step`, `State`, and `memoryEnv`.

## Shared state

The state of a model depends on its roots, so two models have different `State`
types unless their configuration declares the state under `state` (see
[Configuration.md](Configuration.md)). `--emit=lean-state` writes a declared
state to a module of its own, and `--lean-state=MODULE` makes a model import it.
The namespace of the module has the name of the module.

```
isakit --target=aarch64 --config=machine.yaml \
    --emit=lean-state --namespace=UserState -o UserState.lean
isakit --target=aarch64 --config=machine.yaml --lean-state=UserState \
    --program=obj.o --symbol=memcpy --namespace=Memcpy -o Memcpy.lean
```

The models of `machine.yaml` then share `UserState.State`, so a definition about
the state, such as the registers that a calling convention preserves, serves
all of them, and one model can run from the state in which another stops. Each
model still has its own `Outcome`, `Env`, and `Result`. A proof opens the
namespace of the state besides that of the model.

## The Isakit library

| Module | Contents |
|---|---|
| `Isakit.Basic` | `update` with `update_same`, `update_other`, `update_apply`, and `ofList` and `agrees` for tests |
| `Isakit.Memory` | `Memory`, `read`, `write` (widths in bits), `read_write_same`, `read_write_of_disjoint`, `write_apply_of_le`, `read_append` |
| `Isakit.MemEnv` | `MemEnv`, and `Covers p a n`, which says that the `n` bytes at `a` have the property `p`, with `Covers.part` for a part of a range |
| `Isakit.Reaches` | `Code`, `Code.Contains`, and `Reaches`, total correctness of code, with rules for sequences and loops |
| `Isakit.Sep` | assertions about memory, `e ⊨ P`, and the rules for loads and stores |
| `Isakit.AArch64`, `Isakit.X86` | functions that follow AAPCS64 and the System V calling convention |
| `Isakit.Clmul` | `clmul w a b`, the carry-less product at width `w`, with linearity lemmas and `clmul_eq_foldl` |
| `Isakit.Attr`, `Isakit.Exec` | the `isakit_exec` simp set and its model-independent lemmas |
| `Isakit.Carry` | sums and differences with a carry (see [Proofs.md](Proofs.md#instruction-effects)) |
| `Isakit.Link` | the values that a linker writes, with `page`, `pageOffset`, and `Fits` |
| `Isakit.Flags`, `Isakit.Display` | the status flags of RFLAGS, and how goals show states |
| `Isakit.Arith`, `Isakit.Effect` | the `isakit_effect` simp set, the command `isakit_effects`, and the attribute `isakit_effect_of` (see [Proofs.md](Proofs.md#instruction-effects)) |
| `Isakit.Step` | the tactics `isakit_step`, `isakit_simp`, `isakit_unchanged`, and `isakit_preserved` (see [Proofs.md](Proofs.md#program-logic)) |
| `Isakit.Decode` | the tactic `isakit_decode`, which proves the `fetch_<offset>` and `step_<word>` lemmas |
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
