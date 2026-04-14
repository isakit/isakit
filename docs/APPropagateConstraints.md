# APPropagateConstraints Pass

The `ap-propagate-constraints` pass propagates integer range constraints and
bitvector width constraints through the dataflow graph, inserting
`ap.constrain` and `ap.bits.constrain` ops on values where the constraint can
be inferred from the operands.

After this pass, every `!ap.int` and `!ap.bits` value that has a statically
determinable constraint will have an explicit constraint op attached. The
downstream `APMonomorphize` pass reads these constraints to specialize
functions, and `APLower` reads them to determine concrete `iN` types.

This pass runs once, before monomorphization.

## Integer Range Propagation

For `!ap.int` values, the pass propagates ranges using interval arithmetic.
Each `ap.constrain` op establishes a known range for a value. Arithmetic ops
produce ranges derived from their input ranges:

| Op | Input ranges | Output range |
|---|---|---|
| `ap.addi` | `[a, b] + [c, d]` | `[a+c, b+d]` |
| `ap.subi` | `[a, b] - [c, d]` | `[a-d, b-c]` |
| `ap.muli` | `[a, b] * [c, d]` | `[min(ac,ad,bc,bd), max(ac,ad,bc,bd)]` |
| `ap.divi` | `[a, b] / [c, d]` | four corners: `[min, max]` of `a/c, a/d, b/c, b/d` |
| `ap.floordivi` | `[a, b] fdiv [c, d]` | four corners |
| `ap.ceildivi` | `[a, b] cdiv [c, d]` | four corners |
| `ap.remi` | `[a, b] rem [c, d]` | `[-(d-1), d-1]` |
| `ap.negi` | `-[a, b]` | `[-b, -a]` |
| `ap.absi` | `abs([a, b])` | `[0, max(abs(a), abs(b))]` |
| `ap.modi` | `[a, b] mod [c, d]` | `[0, d-1]` (when c > 0) |
| `ap.shli` | `[a, b] << [c, d]` | `[a<<c, b<<d]` (when a,c >= 0) |
| `ap.shri` | `[a, b] >> [c, d]` | `[a>>d, b>>c]` |
| `ap.mini` | `min([a,b], [c,d])` | `[min(a,c), min(b,d)]` |
| `ap.maxi` | `max([a,b], [c,d])` | `[max(a,c), max(b,d)]` |
| `ap.constant N` | | `[N, N]` |
| `ap.extsi iN` | | `[-2^(N-1), 2^(N-1)-1]` |
| `ap.extui iN` | | `[0, 2^N-1]` |

The pass inserts `ap.constrain` on the result and rewrites subsequent uses to
the constrained value.

## Bitvector Width Propagation

For `!ap.bits` values, the pass propagates widths. Each `ap.bits.constrain`
op establishes that a bitvector has a specific width. Bitvector ops produce
widths derived from their input widths:

| Op | Input widths | Output width |
|---|---|---|
| `ap.bits.add/sub/mul` | `W, W` | `W` |
| `ap.bits.and/or/xor` | `W, W` | `W` |
| `ap.bits.not` | `W` | `W` |
| `ap.bits.divu/divs/modu/mods` | `W, W` | `W` |
| `ap.bits.shl/lshr/ashr` | `W, amount` | `W` |
| `ap.bits.inject` | `W, offset, val` | `W` |
| `ap.bits.reverse` | `W` | `W` |
| `ap.bits.concat` | `W1, W2, ...` | `W1 + W2 + ...` |
| `ap.bits.extract` | `W, offset, length` | `length` (if constant) |
| `ap.bits.replicate` | `W, count` | `W * count` (if count constant) |
| `ap.bits.zext/sext` | `W, target` | `target` (if constant) |
| `ap.bits.trunc` | `W, target` | `target` (if constant) |
| `ap.bits.zeros/ones` | `width` | `width` (if constant) |
| `ap.bits.from_static iN` | | `N` |
| `ap.bits.from_int` | `int, width` | `width` (if constant) |

The pass inserts `ap.bits.constrain` on the result with a constant `index`
width.

## Propagation Through Conversions

| Conversion | Inferred constraint |
|---|---|
| `ap.bits.from_static %v : iN` | width `N` on result |
| `ap.bits.to_uint` with width `W` input | range `[0, 2^W - 1]` on result |
| `ap.bits.to_sint` with width `W` input | range `[-2^(W-1), 2^(W-1) - 1]` on result |
| `ap.extsi %v : iN` | range `[-2^(N-1), 2^(N-1) - 1]` on result |
| `ap.extui %v : iN` | range `[0, 2^N - 1]` on result |

## Propagation Through Control Flow

### Block arguments

When multiple predecessors branch to a block with an `!ap.int` or `!ap.bits`
argument, the constraint is the meet of predecessor constraints:

- Integer ranges: widest range covering all predecessors
- Bitvector widths: same width if all predecessors agree, no constraint otherwise

### scf.if results

If both branches yield values with the same constraint, the result gets that
constraint.

### Function arguments

If all callers pass values with the same constraint for a given argument,
the constraint is inserted at the function entry.

### Function results

If all return statements produce values with the same constraint, the
constraint applies at every call site.

## Algorithm

Single forward pass over each function:

1. Collect seed constraints from `ap.constrain`, `ap.bits.constrain`,
   `ap.constant`, `ap.bits.from_static`, `ap.extsi/extui`, and uniform
   call-site analysis.
2. Process ops in forward order. For each AP op with all input constraints
   known, compute the output constraint and insert the constraint op.
3. A single forward pass suffices for acyclic code. Loop back-edges are
   ignored (constraints are not propagated through loops).

## Example

```mlir
// Before:
%x_w = ap.bits.constrain %x, %c32 : !ap.bits
%y = ap.bits.from_static %v : i32 -> !ap.bits
%sum = ap.bits.add %x_w, %y : !ap.bits
%hi = ap.bits.extract %sum, %c16, %c16 : !ap.bits

// After:
%x_w = ap.bits.constrain %x, %c32 : !ap.bits
%y = ap.bits.from_static %v : i32 -> !ap.bits
%y_w = ap.bits.constrain %y, %c32 : !ap.bits
%sum = ap.bits.add %x_w, %y_w : !ap.bits
%sum_w = ap.bits.constrain %sum, %c32 : !ap.bits
%hi = ap.bits.extract %sum_w, %c16, %c16 : !ap.bits
%hi_w = ap.bits.constrain %hi, %c16 : !ap.bits
```
