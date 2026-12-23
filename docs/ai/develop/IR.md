# The intermediate representations

ISAKit has two levels of IR. The **dynamic IR** is what the importers produce: a
direct, uniform translation of a typed AST in which every width and length is a
runtime value. The **static IR** is what the specializer produces: residual
functions over fixed-width types that the backends consume. The dialects are
defined in `include/isakit/Dialect/{AP,Var,ISA}/*.td`, and the `.td` files are
the authoritative list of operations.

## Dynamic IR

**Principles.**

* Uniformly dynamic. Bitvector widths and array lengths are values, even when
  they are literals in the source.
* Value semantics. Bitvectors, integers, reals, records, arrays, and exceptions
  are immutable SSA values. Mutation goes through the `var` dialect.
* Explicit dynamic errors. Every dynamic error of the source is an explicit
  `isa.assert` or `isa.unreachable`. Operations with a precondition, such as
  division, return an unspecified value when it fails, so they stay pure and
  the preceding guard carries the error.
* Facts at boundaries. The importer records what the type checker proved
  (integer constraints, widths, lengths) with `ap.int.assume`,
  `ap.bits.assume_width`, and `isa.array.assume_length`. The interpreter checks
  these facts and the specializer relies on them. A fact from a type assertion
  is marked `asserted`, since it holds only after its check.
* Reuse. Functions use `func`, control flow is unstructured `cf`, booleans are
  `i1` with `arith`, and records and tuples are `hw.struct` (with fields sorted
  by name).

**Types.**

| Source type | IR type |
|---|---|
| integer | `!ap.int` |
| `bits(N)` | `!ap.bits`, with `ap.bits.width` |
| `real` | `!ap.real` |
| `boolean` | `i1` |
| `string` | `!isa.string` |
| enumeration `E` | `!isa.enum<"E", [labels]>` |
| array | `!isa.array<T>` with a runtime length |
| record, tuple | `!hw.struct<...>` |
| exception | `!isa.exception`, with `isa.throw` and `isa.invoke` |
| mutable storage | `!var.ref`, from `var.local` or `var.global` |

**Dialects.**

* `ap` holds arbitrary-precision integers, bitvectors, and reals, with exact
  folders. The arithmetic is shared with the interpreter through
  `lib/Dialect/AP/Arith.cpp`, so folding and execution cannot disagree. Some
  specification library functions are built in as `ap` operations (shifts,
  rotates, extensions, `HighestSetBit`, `LowestSetBit`, `CountOnes`, carry-less
  multiply, and others) because their source bodies have value-dependent
  widths or data-dependent loops that would blow up specialization. Each
  builtin must reproduce the source definition exactly, including its
  preconditions, and the differential tests check this.
* `var` provides locals and globals. It implements MLIR's promotable allocation
  interfaces so that `mem2reg` turns locals into SSA values.
* `isa` holds the remaining constructs: assertions and unreachable,
  `isa.arbitrary` (nondeterministic choice), `isa.cut`, strings and printing,
  enumerations, arrays, exceptions, and `isa.clmul`.

The ASL and Intel importers name each function argument with `isa.name`, and the
Sail importer names those of each root that takes arguments. The importers give
such a root a function `<root>.arguments`, named in its `isa.arguments`, that
returns an unspecified value of each argument with the shape its type gives it.
It takes the arguments of the root that have `isa.parameter`, the parameters of
an ASL function and the type parameters of an Intel one. An argument of an Intel
function that the type of another refers to is also a type parameter, and has
its value. The Sail importer marks the module with `isa.frontend = "sail"` and
the Intel importer with `isa.frontend = "intel"`.

## Static IR

The static IR uses `func`, `cf`, `arith` on `i1`, `comb` and `hw.constant` for
bitvectors and bounded integers, `hw.struct` and `hw.array`, `isa.enum` for
outcomes, `isa.arbitrary`, `isa.cut`, and `isa.clmul`. Every bitvector is a
builtin `iN`. After canonicalization, `arith.select` and `arith` extensions and
truncations may also appear.

Attributes carry everything the backends need, so they need no configuration.

| Attribute | On | Meaning |
|---|---|---|
| `isa.input` | argument | `encoding[high:low]`, `global:<path>`, `impdef:<string>`, or `argument:<path>` |
| `isa.range` | argument or result | bounds of a bounded integer |
| `isa.labels` | argument | labels an enumeration input may hold, when the configuration restricts them |
| `isa.length` | argument or result | length of the state array it is an element of |
| `isa.output` | result | `outcome`, `payload:<type>`, `global:<path>`, `result`, or `result:<path>` |
| `isa.encoding`, `isa.exclude` | root | pattern of the window, and patterns it must not match |
| `isa.typed` | root | the root takes arguments other than an instruction, as `argument:` inputs, and returns its result as `result` outputs |
| `isa.names` | cut | callee argument names of its operands |

A module whose configuration declares the state has the module attribute
`isa.state`, a list of the globals of the state with the `path`, the residual
`type`, and the `range` of each. The attribute `isa.pinned` holds the pinned
paths of the configuration with their values as written.

## Mapping from ASL

The importers follow the typed AST closely. Statements become `cf` blocks, and
`return`, `throw`, `break`, and loop exits are branches. Type parameters become
`!ap.int` arguments. Bitfield accesses are already slices after type checking.
An expression that the type checker synthesized without a type annotation gets
its type from context. The importer sources (`lib/*Import/Import.cpp`) are the
reference for how each construct is lowered, and the lit tests in
`test/ASLImport`, `test/IntelImport`, and `test/SailImport` show the output for
each kind of construct.
