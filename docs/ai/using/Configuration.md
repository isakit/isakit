# Configurations

A configuration is a YAML file that describes the machine and selects the roots
to specialize. The parser is `lib/Specialize/Config.cpp` and the parsed form is
`isakit::spec::Config` in `include/isakit/Specialize/Config.h`. The shipped
configurations in `spec/aarch64`, `spec/riscv`, and `spec/x86_64` (installed
under `configs/` in the sysroot) begin with comments that explain the machine
they describe, and are the best examples.

```yaml
include: el0.yaml
features:
  default: false
  FEAT_FP: true
impdef:
  "Maximum Physical Address Size": 48
pinned:
  PSTATE.EL: '00'
  _FPCR: '0000000000000000000000000000000000000xxxxx0000000000000000000000'
cuts:
  - Mem
classes: [general, float]
exclude:
  - memcms
encodings:
  - CLZ_64_dp_1src
  - encoding: '1 0 0 100010 0 xxxxxxxxxxxx 00010 00011'
    name: add_x3_x2
```

## Keys

| Key | Meaning |
|---|---|
| `include` | one file or a list, relative to this file, and the first key if present |
| `window` | width in bits of the instruction window, taken from the encoding tree when omitted (32 for AArch64 and RISC-V, 120 for x86-64) |
| `features` | map from feature to boolean, plus `default` for unlisted features and `selected` to implement every feature that a selected encoding needs |
| `exclude-unimplemented` | leave out encodings whose features the configuration does not implement |
| `impdef` | values of implementation choices, by string (`ImpDef*` calls) or by function name |
| `pinned` | fixed values of globals or their fields and elements, by path |
| `cuts` | functions that are not evaluated and become abstract operations of the model |
| `state` | globals or their fields, by path, that the state of every model holds |
| `replace` | map from function to replacement, calls to the first call the second |
| `encodings` | selections from the encoding tree |
| `functions` | roots given by function, without a tree |
| `classes` | keep only selected encodings of these instruction classes |
| `exclude` | drop encodings by name, or add bit patterns as exclusions of every encoding |

## Machine

**Features.** Every feature is static. `IsFeatureImplemented` folds to a
constant, so an encoding that needs a missing feature decodes to its undefined
behavior (or a NOP for hints).

**Implementation choices.** A choice without an entry becomes an input of the
model (an `Env` method in Lean), so the model stays general over it. A choice
that the initializer of an immutable global makes, also through another global,
needs an entry when a root reads the global, unless the global is pinned. A
value must have the width and be in the range of the type of the choice.

**Pinned state.** Bitvectors are written in binary, integers in decimal,
booleans as `true` or `false`, and enumerations by label. A bitvector of a
mutable global outside an array may contain `x` bits, which stay inputs while
the pinned bits fold. An enumeration of a mutable global outside an array may be
pinned to several labels separated by `|`, such as `'User | Supervisor |
Machine'`, which leaves it an input holding one of them, so comparisons with the
other labels fold. A path that ends with a pinned value changed, or with an
enumeration outside its labels, ends with the outcome `Unpinned`, so callers
must pass states whose pinned bits and labels match. An integer variable of an
Intel specification outside an array needs no pin when its range is written with
literals and starts at zero, as that of `CPL` does. The language does not check
what is assigned to it, so a path that leaves it outside its range ends with
`Unpinned` too, and callers must pass a value within the range.

**Cuts.** A call to a cut function becomes an `isa.cut` operation, which is an
`Env` method in Lean, an uninterpreted function in SMT-LIB, and an
`isakit_cut_<name>` function that the C runtime defines. Memory accesses,
exception entry, and system register accesses are the usual cuts. A cut's
static parameters, such as access widths, become part of its name, as in
`Mem_64`. A `noreturn` cut ends the instruction with outcome `Cut_<name>`. The
type of the result of a cut must give every bitvector a nonzero width that is
static at the call and every integer a range, also within a tuple. A function
that returns an unconstrained integer or an array cannot be cut, and neither
can one that returns a record with a bitvector or an integer that the caller
does not read.

**State.** The state of a model holds the globals that its roots use. With
`state`, it holds the listed globals instead, in the order of the list, so that
every model of the configuration has the same state. A structure stands for its
fields, and a pinned global is left out. An array of structures, of arrays, or of
bounded integers cannot be listed. A root that uses a global outside the list is
an error of the backend, which names the globals to add.
`user-state.yaml` of each architecture lists the state of user programs and is
included next to a description of the machine.

**Replacements.** `replace` substitutes a function of the specification or a
supplement, which the x86-64 configurations use heavily. Calls inside the
replacement still reach the original.

## Includes

Included files are read first. A feature, choice, or pinned path in the
including file replaces the included value, and lists append without
duplicates. `spec/aarch64/el0.yaml`, `spec/aarch64/system.yaml`,
`spec/riscv/rv64.yaml`, `spec/riscv/hart.yaml`, and `spec/x86_64/base.yaml` are
the shared bases.

## Selections

Each entry of `encodings` is a selector, or a mapping with `encoding` (the
selector) and `name`. A selector is a pattern of the window width (`0`, `1`,
`x`, with spaces and underscores ignored, most significant bit first), or the
name of an encoding, encoding class, or group of the tree. A pattern selects
every allocated encoding whose condition it intersects. Each selected encoding
becomes a root named after the encoding, and an encoding name that appears
more than once in the tree gets `_0`, `_1`, and so on. `name` renames the root
and is only allowed when the selector selects one encoding.

It is an error for a selection to select nothing, to name a missing class, or
for two selections to overlap. Disjoint parts of one encoding may be selected
under different names.

## Functions

An entry of `functions` has `function`, and optionally `name`, `encoding` (a
pattern whose free runs become inputs), and `splits` (bit ranges such as
`'31'` or `'23:22'`, specialized value by value). This form needs no encoding
tree and is used by the tests in `test/Specialize`. Function roots come before
selected roots.

A root without an encoding whose function takes arguments other than the unit
value takes them as inputs: each leaf of an argument is an input named
`argument:<path>`, such as `argument:gva.Virtaddr`, and each leaf below the
structures and unions of the result that a returning path defines is an output
named `result:<path>`, or `result` for a result that is not a structure or
union. An array of bitvectors or booleans is one leaf, and a leaf of zero width
is not an output. A returned string, or an array of anything else, is an error.

`arguments` maps paths of arguments to values written as pinned values are, so
that a leaf holds a value, has some fixed bits, or holds one of some labels. An
integer may also have a range, written as `'0 .. 31'`. Its value or range must
be within its type, and callers must respect the range. An integer has the range
of its type by default. One whose type has no bounds, or allows values with gaps
between them, such as `integer{1, 2, 4, 8}`, needs a value or a range without a
gap when the root uses it. A parameter of an ASL function, such as the `N` of
`bits(N)`, is named like an argument and needs a value, since it decides the
widths of the others. So does an implicit argument of an Intel function, and an
argument that the type of another one refers to. An argument may not be an
array.

```yaml
functions:
  - name: translate_load
    function: translateAddr
    arguments:
      access.tag: 'Load'
      access.Load: 'Data'
      p: 'User | Supervisor | Machine'
  - name: take_exception
    function: AArch64_TakeException
    arguments:
      target_el: '01'
      vect_offset_in: '0 .. 384'
```

A root that other roots cut keeps its body.
