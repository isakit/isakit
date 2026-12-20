# SMT-LIB relations

`isakit -o FILE.smt2` (or `--emit=smt`) writes a relation between machine
states as an SMT-LIB solver scope. The file declares constants for the states,
environments, instructions, outcomes, and payloads, asserts the valid ranges of
the initial state and then the relation, and ends without `check-sat`, so a
goal can be appended:

```
cat model.smt2 goal.smt2 | z3 -in
```

A goal usually asserts the negation of a property and expects `unsat`.

## Kinds of relation

| Options | Relation |
|---|---|
| `--root=NAME`, or a module with one root, one step, and no `--program` | one root: `s0`, `enc0`, `e0` before, `s1`, `e1`, `outcome1`, `payload1.*` after. The file assumes that `enc0` matches the encoding of the root. |
| no `--root`, a module with several roots or `--steps=N` with N > 1 | the step of every root with an encoding, over `--steps=N` steps (1 by default) |
| `--program=ELF --symbol=NAME` | the step of the roots that decode the instructions of the program, over `--steps=N` steps, fetching each instruction at the PC |

A step decodes its instruction `enc<K-1>` with the encodings of the roots in
module order, and every root of a step relation must have an outcome. The
first root that matches determines the state `s<K>`, the environment `e<K>`,
the outcome `outcome<K>`, and the payloads `payload<K>.<Type>.<field>`. An instruction that no root decodes has the
outcome `Undecoded` and leaves the state. A payload that the outcome does not
produce is zero (or the first label).

Each step is `stepAdvance` of the Lean model (see [Lean.md](Lean.md)) when the
model has one: after an instruction that retires without branching, the step
adds 4 to the PC of an Arm model, and the roots of RISC-V and x86-64 models
write the PC themselves. In an Arm model that adds 4 to the PC, an
instruction that executes as a NOP ends early with
`Exception_EndOfInstructionException` whose reason is
`EndOfInstructionReason_Retired`, and the step retires it with the default
payload, as the C runtime does. The Lean `stepAdvance` does not. A step
relation without a program whose model cannot advance the PC, such as an Arm
model whose `Hint_Branch` is cut, gets a warning, and its steps leave the PC
to the roots and do not retire such NOPs.

After a step whose outcome is not `Retired`, the later steps keep its state,
environment, outcome, and payloads, as `run` of the Lean model does. So
`outcome<N>` is the outcome of the first step that did not retire, or
`Retired`. In a model without the outcome `Retired`, every step after the
first keeps the state of the first.

## Programs

With `--program`, the file declares `program.base`, the address at which the
program is loaded. Each step fetches the instruction at offset
`PC - program.base` (`RIP` on x86-64), which must be 64 bits, into
`enc<K-1>`. A program needs a model that advances the PC, and is an error
otherwise. A step at an offset outside the program has the outcome
`Undecoded` and leaves the state, so a run that returns to an address outside
the function stops there with `Undecoded`.
`--steps` should be at least the length of the longest path through the
function plus one, so that the return shows as `Undecoded`.

The relation includes only the roots that decode the instructions of the
program, so the state holds only what those roots read and write.

## Flat memory

`--flat-memory` makes the environment `e<K>` an array
`(Array (_ BitVec 64) (_ BitVec 8))` of bytes. The memory accesses that the
Lean model answers from `Isakit.Memory` read and write it with the byte at the
address least significant: `Mem` of the Arm pseudocode (ignoring the access
descriptor), `X86::Read_Memory` and `X86::Write_Memory`, and the RISC-V
physical accesses `mem_read`, `mem_write_ea`, and `mem_write_value` (answered
with `Ok`) and `exception_vaddr`. The results of every other cut are
uninterpreted functions of the memory and their operands, and those cuts leave
the memory unchanged. So two such cuts with the same operands give the same
result, and a goal proved with a flat memory holds for the environments in
which the other cuts behave this way. The Lean model has no `memoryEnv` for a
model with such cuts. A cut of one of these callees whose signature differs
from the one the Lean model answers gets a warning and is treated as such a
cut.

Without `--flat-memory`, a cut is a pair of uninterpreted functions
`cut.<name>` and `cut.<name>.env` of the environment and its operands, and a
load after a store sees the store only through the environment terms.

## Names

| Name | Meaning |
|---|---|
| `s<K>.<path>` | a field of the state after K steps, named as in the Lean model with leading underscores dropped, such as `s0.PSTATE.N` |
| `e<K>` | the environment after K steps, of sort `Env`, or the flat memory |
| `enc<K>` | the instruction of step K + 1 |
| `outcome<K>`, `payload<K>.<Type>.<field>` | the outcome and payloads of step K |
| `arb<K>.<root>.<n>` | the n-th choice of a root in step K + 1 |
| `impdef.<string>` | an implementation choice, one for the file |
| `cut.<name>` | the functions of a cut |
| `program.base` | the load address of a program |
| `<Enum>.<label>` | a label, such as `Outcome.Retired` |

The logic is the smallest of `QF_BV`, `QF_UFBV`, `QF_ABV`, and `QF_AUFBV`
that covers the file.

`--smt-prefix=P` (`--prefix` of `isakit-smt`) puts `P` before every symbol
that the file declares or defines, including the labels, the sort `Env`, and
the functions of cuts, so `s0.PC` becomes `P` followed by `s0.PC`. A relation
with a prefix sets no logic, so that the relations of several models, each
with its own prefix, can be concatenated into one solver context. The prefix
must be the start of a simple symbol, such as `aarch64.`.

## Writing goals

A goal about a function states the state at entry, including the
preconditions of the architecture, and the property after N steps. The
counterexamples of an incomplete goal point to the missing precondition:

* The PC and `program.base` must be aligned. A branch to a misaligned target
  ends with an alignment fault.
* Return addresses and data addresses must be canonical. A return to a tagged
  or non-canonical address goes elsewhere on AArch64 and faults on x86-64, and
  on x86-64 so does an access whose last byte is past the canonical range.
* On x86-64, the trap flag (bit 8) and the alignment check flag (bit 18) of
  `RFLAGS` should be clear, `Repeat_String_Operation` and
  `MSRLIST__In_Process` zero, and the return address on the stack.
* A store may overwrite the return address or other inputs unless the goal
  separates the addresses.

Symbolic addresses make queries much harder. A concrete `program.base` and
stack pointer, with symbolic arguments, often turns minutes into seconds.

The tests `test/isakit/program.test`, `test/isakit/x86-verification.test`,
and `test/isakit/riscv-verification.test` prove `sum_pair` with the goals in
`test/isakit/Inputs/*sum_pair.smt2`.
