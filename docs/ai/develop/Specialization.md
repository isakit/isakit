# Specialization

`lib/Specialize` (`IsakitSpecialize`) turns dynamic IR and a configuration into
static IR. It contains one evaluation core with two modes: interpreter mode,
which executes the dynamic IR exactly, and partial evaluation, which extends the
same values and operation semantics with dynamic parts and builds residual
code.

| File | Contents |
|---|---|
| `Config.cpp` | YAML configurations (see [../using/Configuration.md](../using/Configuration.md)) |
| `Encodings.cpp` | encoding trees and the expansion of selections into roots |
| `Configured.cpp` | applies features, choices, pins, cuts, and replacements to the module |
| `Value.cpp`, `Evaluator.cpp` | runtime values and interpreter mode |
| `PartialEvaluator.cpp` | the partial evaluator and residual code builder |
| `Reals.cpp` | the representation of dynamic reals |
| `Check.cpp` | `--check`, which compares residual roots with interpreter mode |
| `Simplify.cpp` | canonicalize and cse on the static IR |

## Interpreter mode

The evaluator keeps an explicit frame stack, so the depth of recursion in the
specification does not depend on the host stack. Each operation has a handler
selected by its type. The importers' facts (`assume` operations) are checked
when reached, so the differential tests also test that facts are sound. An
operation with an unspecified or poison operand produces an unspecified or
poison result, and an operation that observes such a value reports an internal
error. `isa.arbitrary` returns zero without a seed. `isakit-run` and
`isakit --run` expose this mode, and the differential tests run the herdtools7
and isa-tools test corpora through it and the reference interpreters.

## Partial evaluation

The partial evaluator walks the dynamic IR of a root and builds the residual
function as it goes. Static operations are evaluated by the interpreter. A path
holds the frames of the unfolded calls, the current values of the globals it has
touched, and the residual block it appends to. At a dynamic branch the path is
copied, each copy runs to the immediate postdominator, and the copies that meet
there are merged with block arguments. A branch in a loop has no postdominator
when a path from it returns or ends with an error, and its copies meet where the
paths that continue the loop join instead. A value that differs between the
copies is dynamic after they meet, as at any other join, except for the bits
of a bitvector that every copy holds as the same constant, which stay static.

**Values.** A static value is a runtime value. A dynamic integer has a residual
value and an exact interval, narrowed by facts and branch conditions, and its
residual type is the smallest signed `iN` (at least two bits) covering the
interval. A dynamic bitvector is a sequence of runs of static bits and residual
bits, so fixed encoding bits stay static after extraction, and its width is
always static. Aggregates are static in shape with possibly dynamic elements.
An unread value stands for the initial content of a global and becomes an input
of the residual function when it is needed.

**Refinement.** A branch refines the values its condition depends on. A
comparison of an integer narrows its interval, an equality of a boolean or a
bitvector with a constant decides it, and a comparison of an enumeration with
a label decides it or removes the label from its possible labels. A refined
value also refines the field of the structure it was extracted from, and a
refined enumeration input stays refined for the later reads of the path,
where copies keep it refined only when all of them do. A value of an
enumeration of one label always holds that label.

**Splits.** When an operation needs a static integer, such as a slice width, an
array length, an exponent, a cut parameter, or the width of a cut result, and
the integer is dynamic with a small range, the path is split on its values, or
on the few function argument bits it depends on. Each copy re-evaluates the
values its assignment determines, and a copy whose assignment contradicts a
branch condition, a known range, or a fact ends with `isa.unreachable`. The
copies merge where they leave the frame of the split or reach the point the path
stops at, except for copies whose live values have different widths, which
continue separately until those values are no longer live. An integer without a
bounded range, or an operation with no residual form, is an error, and the
message lists the unfolded calls of the path.

**Outcomes.** Every path ends with an outcome: `Retired`, `Exception_<type>`,
`Error_<code>`, `Cut_<name>`, or `Unpinned`. The residual function returns the
outcome, the payloads, and the outputs.

**Loops.** Loops with static trip counts are unrolled. Loops with dynamic
conditions are an error. A bitvector always equals itself, so a loop that
repeats until a value it reads stays the same ends when the value cannot change.

**Choices.** An `ARBITRARY` integer without a range has no residual form, so the
partial evaluator takes zero for it, marks the root `isa.fixed`, and rejects
any use that decides control flow or a shape. A merge would spread the zero to
the integers of the other copies, so a copy that holds one stays apart from a
copy that does not while a live boolean or enumeration has different values in
the two, as when a function returns a status with a record that is `ARBITRARY`
on a failure. At most eight copies stay apart at a join for this reason.

## Reals

Floating point in ASL is written with mathematical reals. A real that depends on
the instruction is represented as a sign, an unsigned magnitude of static width,
and an exponent (static or a dynamic integer with an interval). Sums are exact
where the width allows and rounded to odd otherwise, quotients by values other
than powers of two are rounded to odd, products are exact, and comparisons,
roundings, and logarithms read the parts. Rounding to odd at enough extra bits
makes the later rounding to the target format exact. This representation exists
only inside the partial evaluator, so the static IR and the backends have no
real type. Functions such as `FPUnpack` and `FPRoundBase` are specialized from
their ASL like any other code.

RISC-V and x86-64 do not define floating point in their specifications. Their
configurations cut the floating-point operations, and the C runtime implements
them with SoftFloat.

## Encoding trees

An encoding tree maps instruction patterns to the functions of the
specification that execute them. Each specification ships one next to its
serialized AST (`<arch>-<release>-encodings.json`), generated by
`spec/aarch64/encodings.py` from the Arm XML, `spec/x86_64/encodings.py` for
x86-64, and the Sail plugin for RISC-V.

```json
{
  "format": 1, "isa": "A64", "release": "2026-06",
  "root": {
    "name": "root",
    "condition": {"pattern": "xxxx...", "exclude": []},
    "children": [
      {"iclass": "addsub_imm", "condition": {...},
       "encodings": [
         {"name": "ADD_64_addsub_imm", "function": "instr_add_addsub_imm",
          "condition": {"pattern": "100100010xxx...", "exclude": []},
          "class": "general", "title": "ADD (immediate)", "mnemonic": "ADD"}
       ]},
      {"iclass": "UNALLOCATED_1_reserved", "unallocated": true, "condition": {...}}
    ]
  }
}
```

Groups have `children`, instruction classes have `encodings`, and every node has
a condition: a pattern of the window width and a list of excluded patterns.
`Encodings.cpp` expands each selection to the allocated encodings it intersects,
and each becomes a root whose condition is the conjunction of the selection and
the encoding's condition, emitted as `isa.encoding` and `isa.exclude`.

## Debugging specialization failures

* Narrow to one root with `isakit-spec --only=NAME`, keeping the configuration's
  machine. `--keep-going` reports every failing root of a large configuration
  instead of stopping at the first.
* `--check=N` finds disagreements between the static IR and the interpreter. It
  draws the results of cuts from the static IR, and reports a cut whose range
  for an integer leaves out values that its type in the dynamic IR admits.
* `--no-simplify` shows the static IR before canonicalization.
* `isakit --###` and `--save-temps` give the intermediate modules.
