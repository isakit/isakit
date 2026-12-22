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
a bare-metal program or an operating system for RISC-V or AArch64.

```
isakit --target=riscv64 \
    --config=$(isakit --print-sysroot)/riscv64/configs/linux-system.yaml \
    --c-project=rv64-sys --c-runtime=system
make -C rv64-sys -j$(nproc)
./rv64-sys/isakit-system [-d DTB] [-l ADDR:FILE] [-m MIB] [-n STEPS] [-t] \
    ./program
```

The program is an ELF executable whose segments have physical addresses in the
RAM. `-d` loads a device tree at the end of the RAM and passes its address to
the program, `-l` loads a raw image at a physical address, `-m` sets the size of
the RAM, which is 256 MiB by default and which a device tree must describe, `-n`
stops with an error after a number of steps, and `-t` reports each exception and
interrupt. Timer ticks count instructions, so a run without input is repeatable.
On a terminal, Ctrl-A x ends the simulator. A position-independent executable
linked at address 0 is loaded at the start of the RAM. The configuration must
include `system-roots.yaml`, as `linux-system.yaml` does.

The isakit-test-suite repository builds a kernel, a root file system, and a
device tree for each machine, and boots Linux to a shell with
`make linux ARCH=aarch64` or `make linux ARCH=riscv64`.

The AArch64 configuration `linux-system-el2.yaml` gives the processor EL2,
without the virtualization host extensions. The simulator then starts at EL2,
where it can run a hypervisor and its virtual machines, and serves PSCI calls
through `SMC` instead of `HVC`, which its device tree has to say. Its translation
roots are larger, so `linux-system.yaml` suits software that needs only EL1.

### RISC-V

The hart starts in machine mode, with supervisor and user mode, Sv39, and timer
interrupts. The program gets the address of the device tree in `a1`. The RAM
starts at `0x80000000`. The machine has a CLINT at `0x2000000` with a 10 MHz
timer and a 16550 serial port at `0x10000000`, which has no interrupt line and
must be polled. A program with the symbol `tohost` ends the run by storing an
odd value there, whose upper bits are the exit status, as the programs of
riscv-tests do.

An operating system boots from firmware such as OpenSBI, with its kernel as a
raw image:

```
./rv64-sys/isakit-system -d machine.dtb -l 0x80200000:Image fw_jump.elf
```

A program powers the machine off by writing `0x5555` to the test finisher at
`0x100000`.

### AArch64

The processor starts at EL1 with the MMU off, and has EL0 and EL1. The program
is an ELF executable or a Linux `Image`, and gets the address of the device tree
in `x0`:

```
./a64-sys/isakit-system -d machine.dtb Image
```

The machine has the memory map of the `virt` machine of QEMU: the RAM at
`0x40000000`, a GICv3 with its Distributor at `0x8000000` and its Redistributor
at `0x80a0000`, and a PL011 serial port at `0x9000000` with the interrupt 33. The
virtual and physical timers have a frequency of 10 MHz and the interrupts 27 and
30. A program powers the machine off with the PSCI function `SYSTEM_OFF`, which it
calls with `HVC` or `SMC`. The machine has one processor. A write to `TCR_EL1`
that `spec/aarch64/system.yaml` does not allow ends the run with an error.
Software step works, and hardware breakpoints and watchpoints never match, which
the simulator reports when a program enables them.

## Checks

`--c-checks=N` adds a program that compares the C model with the interpreter on
random inputs, which is the way to find disagreements between the C backend
and the specification.

## SMT-LIB relations

The SMT-LIB output is described in [SMT.md](SMT.md).
