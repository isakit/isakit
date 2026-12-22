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

## System-mode simulator

With `--c-runtime=system`, `--c-project` builds `DIR/isakit-system`, which runs
a bare-metal RISC-V program from reset in machine mode, with supervisor and
user mode, Sv39, and timer interrupts.

```
isakit --target=riscv64 \
    --config=$(isakit --print-sysroot)/riscv64/configs/linux-system.yaml \
    --c-project=rv64-sys --c-runtime=system
make -C rv64-sys -j$(nproc)
./rv64-sys/isakit-system [-d DTB] [-l ADDR:FILE] [-m MIB] [-n STEPS] [-t] \
    ./program
```

The program is an ELF executable whose segments have physical addresses in the
RAM, which starts at `0x80000000`. `-d` loads a device tree at the end of the
RAM and passes its address in `a1`, `-l` loads a raw image at a physical
address, `-m` sets the size of the RAM, which is 256 MiB by default and which a
device tree must describe, `-n` stops with an error after a number of steps,
and `-t` reports each trap. The machine has a CLINT at `0x2000000` with a 10
MHz timer and a 16550 serial port at `0x10000000`, which has no interrupt line
and must be polled. Timer ticks count instructions, so a run without input is
repeatable. A position-independent executable linked at address 0 is loaded at
the start of the RAM. A program with the symbol `tohost` ends the run by
storing an odd value there, whose upper bits are the exit status, as the
programs of riscv-tests do. The configuration must include `system-roots.yaml`,
as `linux-system.yaml` does.

An operating system boots from firmware such as OpenSBI, with its kernel as a
raw image:

```
./rv64-sys/isakit-system -d machine.dtb -l 0x80200000:Image fw_jump.elf
```

The isakit-test-suite repository builds these files and boots Linux to a shell
with `make linux ARCH=riscv64`. On a terminal, Ctrl-A x ends the simulator. A
program powers the machine off by writing `0x5555` to the test finisher at
`0x100000`.

## Checks

`--c-checks=N` adds a program that compares the C model with the interpreter on
random inputs, which is the way to find disagreements between the C backend
and the specification.

## SMT-LIB relations

The SMT-LIB output is described in [SMT.md](SMT.md).
