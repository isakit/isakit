# TruffleASL: JIT-Compiled AArch64 Simulation via Truffle

This document describes an approach for generating a high-performance
JIT-compiled AArch64 simulator from the ASL specification using the
Truffle/GraalVM framework. The core idea is to compile ASLIR to Java code
that forms an AArch64 interpreter, with Truffle providing automatic JIT
compilation of hot instruction sequences via Graal's partial evaluation.

## Motivation

ASLKit can compile the AArch64 specification to C, producing a C-based
AArch64 interpreter. This works but is limited to interpreted execution --
every guest instruction is decoded and executed through the C function call
chain on every iteration. To achieve higher performance, we need dynamic
compilation: identifying hot guest instruction sequences and compiling them
to native host code.

The traditional approach to this is building a custom JIT or dynamic binary
translator, which requires significant manual effort and must be
maintained as the ISA evolves. An alternative is to leverage an existing
meta-compilation framework that can automatically derive a JIT from an
interpreter. Two such frameworks exist:

- **RPython** (PyPy): Meta-tracing JIT. Used by Pydrofoil to turn SAIL
  ISA specifications into JIT-compiled emulators.
- **Truffle/GraalVM**: Partial evaluation JIT. A framework for building
  language implementations as self-optimizing interpreters.

We propose using Truffle because partial evaluation handles the highly
polymorphic instruction decode dispatch better than tracing (which must
stitch traces for each instruction type), and because GraalVM is actively
maintained with production-grade optimization infrastructure.

## Architecture Overview

The key insight is that the ASL specification, once compiled, IS an AArch64
interpreter. We are not building an ASL interpreter in Truffle -- we are
compiling the ASL program to Java, producing an AArch64 interpreter that
happens to run on Truffle.

```
Arm XML --> asl-extract --> .asl --> ASLKit Frontend --> ASLIR
                                                           |
                                    ASLIR-to-Java CodeGen (MLIR pass)
                                                           |
                              +----------------------------+
                              |
                +-------------+-------------+
                |   Generated Java Code     |
                |   (instruction semantics, |
                |    decode logic, shared   |
                |    pseudocode)            |
                +-------------+-------------+
                              |
                   +----------+----------+
                   |  Truffle Outer Loop  |
                   |  (fetch-decode-exec  |
                   |   with inline cache) |
                   +----------+----------+
                              |
                         GraalVM JIT
                              |
                    Native AArch64 Simulator
```

There are two distinct levels:

1. **Inner level -- instruction semantics.** Each AArch64 instruction's
   semantics (expressed as ASLIR) are compiled to plain Java methods. These
   are static, fixed computations known at build time. No interpretation
   happens here.

2. **Outer level -- the simulation loop.** The fetch-decode-execute loop
   over the guest AArch64 instruction stream. This is the part that
   benefits from Truffle's JIT: Graal partial-evaluates through the loop,
   inlines hot instruction handlers, and compiles entire guest basic blocks
   to native code.

## Comparison with Pydrofoil

Pydrofoil compiles SAIL specifications to RPython code and relies on
RPython's meta-tracing JIT:

```
SAIL --> JIB IR --> RPython functions --> RPython meta-tracing JIT
```

Our approach is analogous, with Truffle replacing RPython:

```
ASL --> ASLIR --> Java methods --> Graal partial evaluation JIT
```

In both cases the ISA specification is compiled away -- at runtime there is
only generated code in the host language (RPython or Java). The JIT
framework then optimizes the simulation loop.

| Aspect | Pydrofoil (RPython) | TruffleASL (Graal) |
|--------|--------------------|--------------------|
| Compilation unit | Linear trace | Whole function/block |
| Polymorphic dispatch | Trace per path; stitching overhead | Inline caching; PE handles all paths |
| ISA decode (100s of insns) | Trace explosion risk | PE + inline cache; constant-folds decode |
| Bitvector repr | SmallBV / SparseBV / GenericBV classes with RPython JIT hints | `long` (<=64 bit) / `long[]` (>64 bit); widths static from monomorphized ASLIR |
| Peak performance | Good; limited by trace stitching | Better; production Graal optimizer |
| Warm-up | Fast (tracing is incremental) | Slower (PE compiles whole methods) |
| Ecosystem | Mature but niche | Production GraalVM with tooling |

## Type Mapping: ASLIR to Java

ASLIR is monomorphized: every `!asl.bits<N>` has a concrete width known at
code generation time. This eliminates the need for a runtime bitvector
class hierarchy with virtual dispatch.

### Bitvectors

| ASLIR type | Java type | Notes |
|------------|-----------|-------|
| `!asl.bits<N>` (N <= 64) | `long` | Masked to N bits after width-increasing ops. No mask needed for N=64. |
| `!asl.bits<N>` (64 < N <= 128) | Two `long` fields (lo, hi) | Graal escape analysis scalar-replaces the pair. Covers SIMD/NEON. |
| `!asl.bits<N>` (N > 128) | `long[]` | Little-endian, `(N+63)/64` elements. Covers SVE (up to 2048 bits). |

The codegen emits mask constants per width:
```java
static final long MASK_32 = 0xFFFFFFFFL;
static final long MASK_16 = 0xFFFFL;
// N=64: no mask needed (full long range)
```

### Other Types

| ASLIR type | Java type | Notes |
|------------|-----------|-------|
| `!asl.int` | `long` | Sufficient for AArch64 spec values (bit indices, register numbers, byte counts). BigInteger fallback can be added where range analysis proves overflow possible. |
| `!asl.real` | Rational class | Only used in FP rounding specification helpers. Rare. |
| `i1` | `boolean` | |
| `!asl.enum<"T">` | `int` | Enum ordinal. |
| `!asl.record<"T", {...}>` | Generated Java class | Immutable, with final fields. Graal escape analysis eliminates allocation. |
| `!asl.exception<"T", {...}>` | Generated Java exception | Extends `RuntimeException`. |
| `!asl.array<N, T>` | `T[]` | Fixed-size Java array. |
| `!asl.enum_array<"E", T>` | `T[]` | Indexed by enum ordinal. |
| `!asl.string` | `String` | Only used for debug prints. |

### The `!asl.int` Representation

ASL's `integer` type is mathematically unbounded, but in the AArch64
specification the actual values are small: bit indices (0-63), register
numbers (0-31), byte counts, shift amounts, loop bounds. A Java `long`
covers all practical cases.

For correctness, three options exist:

1. **`long` only.** Assert on overflow in debug mode. Sufficient for
   AArch64 simulation.
2. **`long` with explicit overflow promotion.** Use `Math.addExact()` etc.
   and fall back to `BigInteger` on `ArithmeticException`. Correct but
   adds overhead.
3. **Static range analysis.** The planned ASLIR integer range analysis pass
   can prove most values fit in `long` and emit `BigInteger` only where
   needed. This is the proper long-term approach.

## Operation Mapping: ASLIR to Java

### Bitvector Arithmetic (N <= 64)

All `!asl.bits<N>` values are `long`. The codegen emits masking where N < 64.

| ASLIR op | Generated Java |
|----------|----------------|
| `asl.add_bits` | `(a + b) & MASK_N` |
| `asl.sub_bits` | `(a - b) & MASK_N` |
| `asl.and_bits` | `a & b` |
| `asl.or_bits`  | `a \| b` |
| `asl.xor_bits` | `a ^ b` |
| `asl.not_bits` | `~a & MASK_N` |

No mask is needed for AND/OR/XOR since inputs are already masked. No mask
is needed for any operation when N=64.

### Bitvector Shifts

| ASLIR op | Generated Java | Notes |
|----------|----------------|-------|
| `asl.lsl` | `(a << (int)sh) & MASK_N` | Shift amount is `!asl.int` |
| `asl.lsr` | `a >>> (int)sh` | Unsigned right shift; no mask needed |
| `asl.asr` | `(sext64(a, N) >> (int)sh) & MASK_N` | Sign-extend to 64, arithmetic shift, mask |
| `asl.ror` | `((a >>> sh) \| (a << (N - sh))) & MASK_N` | Rotate right |

Where `sext64(val, w)` = `(val << (64 - w)) >> (64 - w)` (sign-extend to 64 bits).

### Slicing and Bit Manipulation

| ASLIR op | Generated Java |
|----------|----------------|
| `asl.slice %x, hi, lo` | `(x >>> (int)lo) & MASK_(hi-lo+1)` |
| `asl.slice_width %x, lo, w` | `(x >>> (int)lo) & MASK_W` |
| `asl.slice_elem %x, idx, w` | `(x >>> (int)(idx*w)) & MASK_W` |
| `asl.get_bit %x, i` | `(x >>> (int)i) & 1L` |
| `asl.set_slice %x, hi, lo, v` | `(x & ~(MASK_(hi-lo+1) << lo)) \| (v << lo)` |
| `asl.set_slice_width %x, lo, w, v` | `(x & ~(MASK_W << lo)) \| (v << lo)` |
| `asl.set_bit %x, i, v` | `(x & ~(1L << i)) \| (v << i)` |
| `asl.concat %hi, %lo` | `(hi << LO_WIDTH) \| lo` |
| `asl.replicate %x, n` | Loop or repeated shift-or |
| `asl.zeros` | `0L` |
| `asl.ones` | `MASK_N` |

### Conversions

| ASLIR op | Generated Java | Notes |
|----------|----------------|-------|
| `asl.cvt_bits_uint` | Identity | `long` value is already the unsigned integer |
| `asl.cvt_bits_sint` | `sext64(val, N)` | Sign-extend to 64 bits |
| `asl.cvt_int_bits` | `val & MASK_N` | Truncate integer to N bits |
| `asl.zero_extend` | Identity | Upper bits already zero in the `long` |
| `asl.sign_extend` | `sext64(val, N_SRC) & MASK_N_DST` | Sign-extend from source width |
| `asl.truncate` | `val & MASK_M` | Mask to narrower width |

### Comparisons

| ASLIR op | Generated Java |
|----------|----------------|
| `asl.eq_bits` / `asl.ne_bits` | `a == b` / `a != b` |
| `asl.eq_int` / `asl.ne_int` | `a == b` / `a != b` |
| `asl.lt_int` / `asl.le_int` | `a < b` / `a <= b` |
| `asl.gt_int` / `asl.ge_int` | `a > b` / `a >= b` |
| `asl.eq_enum` / `asl.ne_enum` | `a == b` / `a != b` |

### Integer Arithmetic

| ASLIR op | Generated Java |
|----------|----------------|
| `asl.add_int` | `a + b` |
| `asl.sub_int` | `a - b` |
| `asl.mul_int` | `a * b` |
| `asl.neg_int` | `-a` |
| `asl.div_int` | `a / b` |
| `asl.fdiv_int` | `Math.floorDiv(a, b)` |
| `asl.frem_int` | `Math.floorMod(a, b)` |
| `asl.exp_int` | Helper method |
| `asl.shl_int` | `a << (int)b` |
| `asl.shr_int` | `a >> (int)b` |

### Mixed Bitvector-Integer

| ASLIR op | Generated Java |
|----------|----------------|
| `asl.add_bits_int` | `(a + b) & MASK_N` |
| `asl.sub_bits_int` | `(a - b) & MASK_N` |

### Control Flow

| ASLIR op | Generated Java |
|----------|----------------|
| `asl.if` | `if (cond) { ... } else { ... }` |
| `asl.for %i = lo to hi` | `for (long i = lo; i <= hi; i++)` |
| `asl.for %i = lo downto hi` | `for (long i = lo; i >= hi; i--)` |
| `asl.while` | `while (cond) { ... }` |
| `asl.case` / `asl.when` | `if/else if` chain or `switch` |
| `asl.call` | Direct Java method call |
| `asl.return` | `return` statement |

For `asl.if` with yielded values, the codegen introduces a temporary
variable:
```java
long result;
if (cond) {
    result = ...;
} else {
    result = ...;
}
```

For `asl.for` / `asl.while` with `iter_args`, the codegen introduces
mutable variables for the loop-carried state:
```java
long acc = init;
for (long i = lo; i <= hi; i++) {
    acc = ...;
}
```

Early `asl.return` inside nested control flow compiles to a Java `return`
directly, since each ASL function becomes a Java method.

### State Operations

| ASLIR op | Generated Java |
|----------|----------------|
| `asl.read_reg "X"[%n]` | `cpu.x[(int)n]` |
| `asl.write_reg "X"[%n], %v` | `cpu.x[(int)n] = v` |
| `asl.read_reg "R"` | `cpu.r` |
| `asl.write_reg "R", %v` | `cpu.r = v` |
| `asl.read_mem %addr, %sz` | `memory.read(addr, (int)sz)` |
| `asl.write_mem %addr, %sz, %v` | `memory.write(addr, (int)sz, v)` |
| `asl.read_global "name"` | `cpu.name` |
| `asl.write_global "name", %v` | `cpu.name = v` |

### Records

| ASLIR op | Generated Java |
|----------|----------------|
| `asl.record "T", %f1, %f2` | `new T(f1, f2)` |
| `asl.get_field "fld", %r` | `r.fld` |
| `asl.set_field "fld", %r, %v` | `new T(r.f1, v, r.f3)` (copy with field replaced) |

Records are immutable in ASLIR (functional update). Each record type
becomes a Java class with `final` fields. Graal's escape analysis
eliminates the allocation when the record does not escape.

### Exception Handling

| ASLIR op | Generated Java |
|----------|----------------|
| `asl.try { ... } catch("E") { ... }` | `try { ... } catch (E e) { ... }` |
| `asl.exception "T", %f1, %f2` | `new T(f1, f2)` |
| `asl.throw %exc` | `throw exc` |

### Miscellaneous

| ASLIR op | Generated Java |
|----------|----------------|
| `asl.assert %c, "msg"` | `if (!c) throw new AssertionError("msg")` |
| `asl.unreachable` | `throw new UnreachableError()` |
| `asl.print` | `System.out.println(...)` or no-op |
| `asl.arbitrary` | `0L` (implementation-defined default) |

### Real Arithmetic

Real operations (`asl.add_real`, `asl.mul_real`, `asl.div_real`, etc.) are
only used in the floating-point rounding specification. They require exact
rational arithmetic and can be implemented with a simple `Rational` class
backed by `BigInteger` numerator/denominator, or `BigDecimal`. These are
not on the hot path.

## Wide Bitvectors (N > 64)

### 128-bit (SIMD/NEON)

The codegen represents `!asl.bits<128>` as a pair of `long` values. Graal's
escape analysis scalar-replaces the pair into registers.

```java
// asl.add_bits on !asl.bits<128>
static long[] addBits128(long aLo, long aHi, long bLo, long bHi) {
    long lo = aLo + bLo;
    long carry = Long.compareUnsigned(lo, aLo) < 0 ? 1L : 0L;
    long hi = aHi + bHi + carry;
    return new long[]{lo, hi};
}
```

In Pydrofoil, the analogous situation is handled by `SparseBitVector`
(stores only the lower 64 bits when upper bits are zero) and
`GenericBitVector` (array of `r_uint` words). The Java approach is
simpler because Graal's escape analysis eliminates the intermediate objects
automatically, while Pydrofoil needs explicit representation classes with
RPython JIT hints (`@always_inline`, `@jit.elidable`, `@jit.unroll_safe`)
to achieve similar results.

### SVE (up to 2048 bits)

For SVE scalable vectors, use `long[]` with `(N+63)/64` elements. These
are uncommon enough that array allocation overhead is acceptable.

## The Truffle Outer Loop

The only Truffle-specific code is the simulation loop -- the
fetch-decode-execute cycle over guest AArch64 instructions. This is where
Truffle's inline caching and Graal's partial evaluation provide the JIT.

### Dispatch with Inline Caching

```java
class StepNode extends Node {
    // Inline cache: same encoding at same PC dispatches directly
    // to the cached handler without re-decoding.
    @Specialization(guards = "encoding == cachedEncoding", limit = "8")
    void doCached(long pc, int encoding,
            @Cached("encoding") int cachedEncoding,
            @Cached("decode(encoding)") InsnHandler handler) {
        handler.execute(cpu, encoding);
    }

    @Specialization(replaces = "doCached")
    void doGeneric(long pc, int encoding) {
        decode(encoding).execute(cpu, encoding);
    }
}

class SimulationLoop extends Node implements RepeatingNode {
    @Child StepNode step = StepNodeGen.create();

    public boolean executeRepeating(VirtualFrame frame) {
        long pc = cpu.pc;
        int encoding = memory.read32(pc);
        step.execute(pc, encoding);
        return cpu.running;
    }
}
```

When Graal compiles a hot path through this loop:

1. The inline cache resolves `encoding` to a constant `handler`.
2. Partial evaluation inlines `handler.execute()` -- the generated Java
   code for that instruction's semantics.
3. Inside the inlined code, register indices and immediates decoded from
   the constant encoding are themselves constants.
4. Graal constant-folds all mask/shift operations.
5. Result: native host code for that guest instruction with no
   interpretation overhead.

For hot basic blocks, Graal chains multiple loop iterations, inlining each
instruction's handler, producing a single compiled native block -- equivalent
to what a hand-written dynamic binary translator would produce.

### CPU State

```java
class CpuState {
    long pc;
    long[] x = new long[32];  // General-purpose registers
    long sp;
    boolean n, z, c, v;       // NZCV flags
    boolean running;
    // ... other architectural state
}
```

Frequently accessed fields (PC, flags) should use
`@CompilationFinal` or Graal's value profiling so that partial evaluation
can specialize on them where appropriate.

## Implementation Plan

### New Components

| Component | Language | Estimated LOC | Description |
|-----------|----------|---------------|-------------|
| ASLIR-to-Java codegen | C++ | ~2,000 | MLIR visitor that emits Java source from ASLIR. Same complexity as a C codegen pass. |
| Generated instruction semantics | Java (generated) | ~50,000+ | One method per ASL function. All generated. |
| Generated decode logic | Java (generated) | ~5,000 | Switch/if chains from ASL decode tables. |
| CPU state model | Java | ~200 | Register file, memory interface, globals. |
| Truffle simulation loop | Java | ~300 | LoopNode + inline cache dispatch. |
| Runtime helpers | Java | ~500 | `sext64`, wide bitvector ops, rational arithmetic. |

### Pipeline

1. Extract and merge the ASL specification (existing tooling).
2. Parse and type-check through the ASLKit frontend (existing).
3. Lower to ASLIR (IRGen -- in progress).
4. Run ASLIR optimization passes (inlining, constant folding, DCE).
5. Run the ASLIR-to-Java codegen pass to emit Java source.
6. Compile the generated Java + hand-written Truffle framework with
   GraalVM.
7. Run the resulting AArch64 simulator on GraalVM.

### Dependencies

- GraalVM (JDK with Graal compiler and Truffle framework)
- ASLIR IRGen pass (Phase 2 of ASLIR implementation)
- ASLIR optimization passes (at minimum: inlining and constant folding)
