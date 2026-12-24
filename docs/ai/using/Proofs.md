# Proof patterns

This document describes how to structure proofs about machine code against
generated Lean models. It assumes the model structure described in
[Lean.md](Lean.md). The patterns come from the proofs of AWS-LC routines in the
`isakit/aws-lc-proofs` repository, which is the best reference for complete
proofs. Small program proofs for each architecture are in
`test/isakit/Inputs/*sum_pair.lean`.

## Project layout

A proof about one function is split into layers, so that each layer is proved
with the tools that suit it.

| File | Contents |
|---|---|
| `Model.lean` | the generated model, regenerated with the driver and never edited |
| `Insts.lean` | one lemma per instruction stating its effect on the state |
| `Exec.lean` | the run of the program, rewritten with the instruction lemmas into a pure function `impl` of the inputs |
| `Algebra.lean` | `impl` equals the mathematical specification |
| `Correct.lean` | the main theorem, which combines the two |
| `Test.lean` | the model run on concrete inputs, checking the specification before proving |

The model is generated from an object file with program mode.

```
isakit --target=aarch64 --config=configs/base.yaml \
    --program=obj.o --symbol=gcm_gmult_v8 \
    --namespace=AwsLc.GcmGmultV8.Model --lean-tests=10 -o Model.lean
```

A configuration for a proof is usually smaller than `linux-user.yaml`. It
enables `features: {selected: true}` so that only the features of the program's
instructions are implemented, pins the state the proof does not vary (`PSTATE`,
`FPCR`, `CPACR_EL1`), and cuts memory and exception entry so that the model
gets the `memoryEnv` instance. Fixing more state gives smaller roots.

## Instruction lemmas

Each root is stated once as an equation that gives its result in terms of
readable views of the state. Proofs about the program then rewrite with these
lemmas and never unfold the roots again.

```lean
def V (s : State) (i : BitVec 5) : BitVec 128 := (s.Z i).extractLsb' 0 128

def setV (s : State) (i : BitVec 5) (v : BitVec 128) : State :=
  { s with Z := Isakit.update s.Z i (0#1920 ++ v) }

theorem ext_v20_v20 (s : State) (e : MemEnv) :
    w6e144294 s e 0x6e144294#32 =
      ⟨.Retired, setV s 20#5 (swap (V s 20#5)), e⟩ := by
  inst_tac w6e144294
```

The proof unfolds the root, reduces the equation of results to equations of the
fields that differ, and closes those with `bv_decide`. A tactic macro keeps the
proofs uniform.

```lean
macro "inst_tac" root:ident : tactic => `(tactic| (
  unfold $root
  simp only [setV, V, memoryEnv_Mem_64, memoryEnv_Mem_set_64, read_128,
    Result.mk.injEq, State.mk.injEq, update_eq_update, update2_eq_update2,
    BitVec.reduceEq, and_true, true_and]
  all_goals bv_decide (config := { timeout := 300 })))
```

`update_eq_update` (two updates at the same index are equal when the values
are) and `update2_eq_update2` (the same for two distinct indices) turn equations
of register files into equations of values. These lemmas are mechanical enough
to generate from the disassembly, as `tools/insts.py` in `aws-lc-proofs` does.

When the specification defines an operation itself, such as a carry-less
product, prove once that it equals the model's form (`Isakit.clmul` with
`Isakit.clmul_eq_foldl`) and add that equation to the simp set.

## Instruction effects

`isakit_effects M` proves a theorem `M.effect_<instruction>` for every
instruction of the model `M`, which gives the state and the environment after it,
and adds it to `isakit_exec`. It does not need a rule for each mnemonic. It
reduces the root of the instruction with `isakit_exec` and `isakit_effect`, and
assumes each condition without which the instruction does not retire. A condition
that matters in one case only is assumed for that case. For
`subs x2, x2, #1` and a conditional branch to the start of a loop it proves the
following, without the fields that do not change.

```lean
effect_f1000442 (s) (e) : wf1000442 s e 0xf1000442#32 = ⟨.Retired, { s with
  R := update s.R 2#5 (s.R 2#5 - 1#64),
  PSTATE := { N := (s.R 2#5 - 1#64).msb, Z := s.R 2#5 - 1#64 == 0#64,
              C := decide (1#64 ≤ s.R 2#5), V := (s.R 2#5).ssubOverflow 1#64 } }, e⟩
effect_54ffffa1 (s) (e)
  (h1 : s.PSTATE.Z = false → (s.PC - 12#64).extractLsb' 55 9 = 0#9) : ...
```

A theorem has the conditions as hypotheses, such as a branch target without a
tag, a stack pointer that is a multiple of 16, or a canonical address
(`X86.canonical`, which `X86.User.canonical_add` proves for user memory). `assuming` adds
predicates of the state to every theorem, such as the byte order of memory
accesses.

```lean
isakit_effects CopyWord assuming fun s => s.SCTLR_EL1.getLsbD 24 = false
```

A model with the registers of the System V convention assumes `X86.Running`. An
iteration of a repeated string instruction assumes `X86.Repeating`, which holds
between the iterations too and follows from `X86.Running`. Both state that the
resume flag is clear, as it is after every instruction, so that an instruction that
does not use the flags leaves RFLAGS. The command warns about an instruction without a
theorem and says why. An instruction may not retire, such as a vector instruction when
the configuration disables the vector unit, or exceed the limits of simp, as those with
a loop over the bits of a register do.
`set_option maxHeartbeats` applies to each instruction. A model needs `memoryEnv`,
so one with exclusive accesses or floating point has no effects.

A theorem with the attribute `isakit_effect_of` gives an instruction its effect in
place of the command, which it precedes. The model has the loops of the specification
unrolled, and the theorem can state the operation that they compute:

```lean
@[isakit_effect_of] theorem clz_x0 (s : State) (e : MemEnv) :
    M.wdac01000 s e 0xdac01000#32 =
      { outcome := .Retired, state := { s with R := update s.R 0#5 (s.R 0#5).clz }, env := e } := by
  unfold M.wdac01000
  extract_lets
  congr 3
  bv_decide
```

An instruction that also leaves flags undefined, such as `bsr`, has a long effect. A
lemma about its loop with the attribute `isakit_effect` can let the command derive the
rest.

Some flags keep the comparison by which the specification computes them: those of
comparisons with a shifted or extended register, of `sbb` with an immediate other
than 0, and of `add` with the same register twice.

**Display.** Goals show a state as the state before with the fields that differ,
such as `{ s with GPR := ..., RIP := ... }`. `..` at the end stands for fields that
only record the instruction in progress, and for the parity and adjust flags of
`X86.withFlags`, which is RFLAGS with other status flags. `set_option
isakit.pp.fields true` shows every field. Text copied from a goal with `..` does not
elaborate.

**Carries.** An instruction that adds with a carry computes
`x + (y + (0#63 ++ BitVec.ofBool c))` and the carry `addCarry x y c`, and one that
subtracts with a borrow computes `x - (y + (0#63 ++ BitVec.ofBool b))` and
`subBorrow x y b`. The carry flag of Arm is the opposite of the borrow, so
`sbcs` has `b` as `!s.PSTATE.C`. `addOverflow` and `subOverflow` are the signed
overflows. `Isakit.Carry` has the facts about them.

* `isakit_words` rewrites the sum, the difference, `addCarry`, and `subBorrow` of
  appends such as `x₁ ++ x₀` to the words and the flags that a chain of these
  instructions computes. State the carry of a long sum as `addCarry a b false`, which
  `addCarry_false` relates to `a + b < a`.
* `toNat_add_carry` and `toNat_sub_borrow` state an instruction as an equation of
  natural numbers, such as `r + 2 ^ 64 * carry = x + y + c`, and `toNat_add_lt` and
  `toNat_sub_lt` the first one of a chain.

## Running the program

A straight-line function runs with one `simp only` call over `run`, `stepi`,
`stepAdvance`, `isakit_exec`, and the instruction lemmas. `isakit_exec`
fetches each instruction, selects its root, reduces PC arithmetic, and reads
register files through earlier updates (the simproc `Isakit.reduceUpdate`).

The result is stated against a definition `impl` that mirrors the program with
one `let` per instruction, which keeps the execution proof separate from the
algebra.

```lean
theorem run_eq (base : BitVec 64) (s : State) (e : MemEnv) (h_pc : s.PC = base)
    (h_lr : (s.R 30#5).extractLsb' 55 9 = 0#9) (h_safe : e.safe)
    (h_read : Covers e.readable (s.R 0#5) 16)
    (h_write : Covers e.writable (s.R 0#5) 16) :
    let r := run base program.length s e
    r.outcome = .Retired ∧ r.state.PC = s.R 30#5 ∧ r.state.R = s.R ∧
    r.env.mem.read (s.R 0#5) 128 = impl (e.mem.read (s.R 0#5) 128) ... ∧
    (∀ a, 16#64 ≤ a - s.R 0#5 → r.env.mem a = e.mem a) ∧ r.env.safe ∧
    ∀ i, i ∉ [0#5, 1#5, 2#5, 3#5, 17#5] → r.state.Z i = s.Z i := by
  subst h_pc
  exec_simp
  ...
```

A complete theorem states the outcome, the return PC, the results, a memory
frame (every address outside the written range is unchanged), that the accesses
are safe, and a register frame (registers outside a list are unchanged). Run
for `program.length` steps: `run_mono` and `run_exit` make the result the same
for any larger count once the function has returned.

Hypotheses that the specification needs show up as goals the simp call cannot
close. A return through `RET` needs the return address to pass the checks the
specification makes on branch targets, which for these proofs is that its top
nine bits are clear (`h_lr` above). Code with internal branches needs a bound
on `base`, such as `base < 0x7fffffffff0000#64`, so that the branch targets
inside the program pass the same check.

## Memory

Use the `Isakit.Memory` lemmas rather than unfolding `read` and `write`.

* `Memory.read_append` splits a read into two, which turns a 128-bit load into
  two 64-bit halves as the model performs it.
* `Memory.read_write_same` and `Memory.read_write_of_disjoint` read through a
  write.
* `Memory.write_apply_of_le` gives the frame: a write leaves the bytes it does
  not cover unchanged.

The side conditions are address arithmetic, which `bv_omega` closes.

The `safe` field of the final environment is a conjunction with
`Covers e.readable a n` for each read and `Covers e.writable a n` for each write.
A theorem assumes `Covers` of the whole range that the program may access, and
`Covers.part` gives the conjunct of each access. Alternatively,
`MemEnv.loaded_of_covers` rewrites the environment after an allowed read to the
environment before it, which keeps the environment of a segment that only reads
unchanged, and `MemEnv.stored_of_covers` rewrites an allowed write to a change of
`mem`.

## Branches and loops

For code with branches, prove a lemma per straight-line segment in the form

```lean
∃ s' e', run base n s e = ⟨.Retired, s', e'⟩ ∧ s'.PC = ... ∧ ...
```

where the PC after the segment is an `if` on the branch condition. Compose
segments with a corollary of `run_add`.

```lean
theorem run_seq {base : BitVec 64} {n k : Nat} {s s' : State} {e e' : MemEnv}
    (h : run base n s e = ⟨.Retired, s', e'⟩) :
    run base (n + k) s e = run base k s' e' := by
  rw [run_add, h]
```

A loop is proved by induction on the number of iterations remaining, with an
invariant over the state at the loop head: the PC, the counter register as a
function of the iteration count, and the accumulated value as the
specification applied to the blocks processed so far. Each case uses the
segment lemma for one iteration and decides the loop branch with `bv_omega`.

## Program logic

`Isakit.Reaches`, `Isakit.Sep`, `Isakit.AArch64`, and `Isakit.X86` support proofs
about functions that call each other, each with a model of its own. The models
share a state (see [Lean.md](Lean.md#shared-state)). `test/isakit/Inputs/calls.lean`
and `x86_calls.lean` are complete examples.

**Execution.** `Reaches c post (s, e)` says that the code `c` runs from the state
`s` and the environment `e` to a state and an environment that satisfy `post`, so
it includes termination. `code base` of a model is its program as code, and
`code_run` starts a proof of `Reaches` with a run of some instructions. `Reaches.seq`
composes runs, and `Reaches.loop` and `Reaches.countdown` prove loops from an
invariant. A loop over an array is often shorter by induction on the list of its
elements, with the elements already processed in the frame.

**Calls.** A function is specified for its own `code`, and a caller for every code
`c` with `c.Contains (code base)` and `c.Contains (Callee.code base')`. The
specification of the callee applies to `c` by `Function.contains`. `Code.union`
is a code that contains both functions when their addresses differ, which
`code_none` shows.

**Memory.** `e ⊨ P` says that `e` has the memory that the assertion `P` describes
and that every access so far was allowed.

| Assertion | Memory |
|---|---|
| `a ↦[w] v` | the `w` bits at `a` are `v`, which the program may read and write |
| `a ↦ᵣ[w] v` | the same bits, which the program may only read |
| `pointsTo a w v writable` | either of them |
| `bytes a l`, `bytes a l false` | the list of bytes `l` at `a`, writable or only readable |
| `owned a n` | `n` bytes at `a` with any values, which the program may read and write |
| `P ⋆ Q` | separate parts of memory for `P` and `Q` |
| `Assertion.pure p` | no memory, and `p` holds |

`Satisfies.load` gives the value of a read and shows that it leaves the
environment, and `Satisfies.store` gives the environment after a write. Both need
the accessed part first, and `sep_exact h` closes a goal that has the parts of `h`
in another order. `Satisfies.of_owned` names the unknown value of owned memory,
and `owned_add`, `bytes_cons`, `bytes_append`, and `pointsTo_append` divide a
range.

A function that only reads its argument should be specified for every value of
`writable`, as `copy_spec` in the example is. A caller that passes memory it may
write then gets it back as such. A specification with `↦ᵣ` would lose the
permission, since `Satisfies.read_only` has no inverse. Two arguments that overlap
are not separate, even when both are only read, and need a specification of their
own.

**Calling conventions.** `AArch64.Function c entry stack pre post` says that `c`
has a function at `entry` that follows AAPCS64 and uses at most `stack` bytes
below SP. `pre` and `post` are assertions about the state at the call and at the
return, and the preserved registers, the stack, and the memory outside `pre` are
part of the definition. `X86.Function` is the same for the System V convention,
whose return address is on the stack. `Function.weaken` changes `pre`, `post`, and
the size of the stack, and `Function.frame` adds memory to both assertions.

A call also preserves `Registers.control`, which holds every field of the state
that the emitter does not know to be one that calls change, such as `SCTLR_EL1`,
`TPIDR_EL0`, `FPCR`, the FS segment, and the control bits of MXCSR. A function that
is specified to change one of them does not satisfy `Function`. The state of the
x87 FPU other than its control word may change, so a specification says itself
that the stack of the FPU is empty where that matters. The definitions do not
cover arguments and results on the stack or the registers of SVE and SME, and
they accept a function that stores below SP, which AAPCS64 forbids and the
System V convention allows for 128 bytes. RISC-V has no such definition.

**Steps.** `isakit_step` runs the instruction at the PC in a goal
`Reaches c post (s, e)`, and `isakit_step n` runs `n` of them. `c` is the `code`
of a model or contains it by a hypothesis, and the model needs its
`isakit_effects`.

* The hypotheses of the goal simplify the state, so an equation for the PC finds
  the instruction and one for a register replaces it.
* An equation of the hypotheses rewrites a register or a value in memory when one
  side is one, and otherwise its left side.
* A load takes its value from a hypothesis `e ⊨ P`, and a store changes it. The
  assertion needs a part with the address and the size of the access, written as
  `pointsTo` or `owned`, so divide a larger part first. An address may differ in
  form when `bv_omega` or `bv_decide` proves that it is equal, as
  `a + i <<< 3` and `a + 8#64 * i` are.
* A store or an undefined flag gives a new environment with the name of the old one.
  Of the old one only what `e ⊨ P` says is kept, and not, for example, that
  `e.choices` are the same.
* `isakit_side` proves the conditions of the instruction from the hypotheses, and
  `macro_rules` can extend it. A condition that it does not prove becomes a goal
  `side`.
* After a conditional branch the PC is an `if`, and the next step needs a
  hypothesis that decides it, such as `s.R 1#5 < s.R 2#5` after `cmp x1, x2`.
  `by_cases` gives one for each case.

`isakit_simp` brings the goal, or hypotheses with `at`, to the same form.
`isakit_unchanged` proves that registers do not change, as in
`∀ i, i ∉ [0#5, 1#5] → s'.R i = s.R i`, from the updates of `s'` and from hypotheses
that state the same about the states between the two. `isakit_preserved` proves
`Preserved s s'` in this way.
At a call, apply the specification of the callee with `Reaches.seq`, as the
examples do.

A function that refers to symbols needs a hypothesis `Linked base sym` (see
[Lean.md](Lean.md#programs)), from which `isakit_step` proves the conditions of its
instructions. An address then has the form `sym.table + 8#64`, and a call goes to
`sym.callee`. The callee may have a model at that address, or only a specification
`Function c sym.callee ..`. `test/isakit/Inputs/linked.lean` has examples of both kinds
of symbols.

Without `isakit_effects`, state the instructions that compute flags or branches as
lemmas in natural terms before running them, such as the flags of `subs x2, x2, #1` in terms of
`s.R 2#5 - 1#64`. A branch on the form of the specification, which adds the
complement of the operand, makes `simp` reduce a large literal in unary and
exceed the recursion limit.

## Performance

* Keep every rewriting step as `simp only` with an explicit lemma list. Plain
  `simp` over a large model is slow and unpredictable.
* Long runs may need `simp (config := { maxSteps := ... })`, and large
  comparisons may need a longer `bv_decide` timeout.
* Mark constants `@[irreducible]` when they should stay symbolic during
  execution, and unfold them only where `bv_decide` needs their value.
* Prove instruction lemmas once and reuse them, rather than unfolding roots in
  every execution proof.
* Use `set_option linter.unusedSimpArgs false` in files whose shared simp sets
  include lemmas that some calls do not use.

## Checking the result

Proofs do not use `sorry`. `bv_decide` and `native_decide` run compiled
code, for which each use adds an axiom with `_native.bv_decide` or
`_native.native_decide` in its name. Lemmas of the library that use `bv_decide`,
such as `Isakit.Effect.branch_target`, add theirs. Check main theorems with
`#print axioms` to make sure that no axioms other than these, `propext`,
`Classical.choice`, and `Quot.sound` appear. Before proving, run the model on test vectors in a
`Test.lean` file with `#guard` to confirm that the specification and the
memory layout assumptions are right.
