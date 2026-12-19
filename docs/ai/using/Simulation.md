# C simulators and SMT-LIB

## User-mode simulators

`isakit --c-project=DIR` writes a C model of the configuration's roots, a copy
of the user-mode runtime, and a Makefile that builds `DIR/isakit-user`, which
runs a statically linked Linux program.

```
isakit --target=aarch64 \
    --config=$(isakit --print-sysroot)/aarch64/configs/linux-user.yaml \
    --c-project=a64-sim
make -C a64-sim -j$(nproc)
./a64-sim/isakit-user ./hello [args...]
```

The configurations meant for this are `linux-user.yaml` for each architecture.
The C model is large (millions of lines for AArch64) and is spread over 16
files by default (`--c-parts`). Building needs clang 18 or newer for
`_BitInt`, and on AArch64 hosts also
`-Xclang -fexperimental-max-bitint-width=8388608`. The Makefile builds with
ThinLTO and links with lld. Setting `ISAKIT_STATS` in the environment makes
the runtime print statistics.

The runtime (`runtime/`) has a part shared by every guest
(`runtime/common`: guest memory and Linux system calls) and a directory per
architecture with the ELF loader, the step loop, and the definitions of the
model's cuts. RISC-V and x86-64 use Berkeley SoftFloat (`runtime/softfloat`)
for the floating-point operations that their configurations cut.

`--c-checks=N` adds a program that compares the C model with the interpreter on
random inputs, which is the way to find disagreements between the C backend
and the specification.

## SMT-LIB relations

`isakit -o model.smt2 --root=NAME` writes a relation between the state before
and after one root. The file declares constants for the state before (`s0.*`)
and after (`s1.*`), the environment (`e0`, `e1`), the instruction (`enc0`),
the outcome (`outcome1`), and the implementation choices (`impdef.*`). Cuts
are uninterpreted functions (`cut.<name>`), and enumeration labels are
`define-fun` constants such as `Outcome.Retired`. It asserts the valid ranges
of the initial state and then the relation, and ends without `check-sat`, so a
goal can be appended. The logic is the smallest of `QF_BV`, `QF_UFBV`,
`QF_ABV`, and `QF_AUFBV` that covers the file. State paths are named as in the
Lean model with leading underscores dropped, so `PSTATE.N` is `s0.PSTATE.N`.
