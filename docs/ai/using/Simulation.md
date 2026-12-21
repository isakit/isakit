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

The configurations meant for this are `linux-user.yaml` for each architecture,
and for x86-64 also `x86-64-v3.yaml`, which adds the extensions of that level
of the psABI, among them AVX, AVX2, and FMA. The SDM does not publish
VZEROUPPER, VZEROALL, or the gathers, so a program that uses them stops with an
undefined instruction, and the CPUID of the runtime reports the features of the
baseline. The C model is large (millions of lines for AArch64) and is spread
over 16 files by default (`--c-parts`). Building needs clang 18 or newer for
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

The SMT-LIB output is described in [SMT.md](SMT.md).
