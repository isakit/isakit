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
a bare-metal program or an operating system.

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

The isakit-test-suite repository builds a kernel and a root file system for each
machine, with the device tree of the AArch64 and RISC-V ones, and boots Linux to
a shell with `make linux ARCH=aarch64`, or `riscv64`, `riscv32`, or `x86_64`.

The AArch64 configuration `linux-system-el2.yaml` gives the processor EL2,
without the virtualization host extensions. The simulator then starts at EL2,
where it can run a hypervisor and its virtual machines, and serves PSCI calls
through `SMC` instead of `HVC`, which its device tree has to say. Its translation
roots are larger, so `linux-system.yaml` suits software that needs only EL1.

`linux-system-el3.yaml` adds EL3 and the Secure state to that processor. The
simulator starts at EL3 and serves no PSCI calls, so the program is firmware that
does, such as Trusted Firmware-A for the `qemu` platform. `-l` loads its other
images into the flash memory at address 0 and into the RAM:

```
./arm-sys/isakit-system -l 0x40000:fip.bin -l 0x40000000:machine.dtb \
    -l 0x40200000:Image bl1.elf
```

Only the Secure state reaches the flash memory, 16 MiB of RAM at `0xe000000`, a
second serial port at `0x9040000`, and a GPIO controller at `0x90b0000`, whose
line 0 powers the machine off. The processor has no performance monitor, and the
machine has no `fw_cfg` device, both of which Trusted Firmware-A expects unless
its sources are changed. `make check-firmware` of the isakit-test-suite
repository builds the firmware and boots Linux with it.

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

With `--target=riscv32` and `riscv32/configs/linux-system.yaml`, the machine is
the same with an RV32 hart, whose supervisor mode has Sv32. OpenSBI starts the
kernel at `0x80400000` on it.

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

### x86-64

The processor starts at CPL 0 in 64-bit mode, as the 64-bit boot protocol of
Linux defines: the first 4 GiB of memory are mapped to themselves, and `rsi`
holds the address of the boot parameters, which have a map of the memory. The
program is an ELF executable, such as the `vmlinux` of a kernel, whose command
line has to be built in:

```
./x64-sys/isakit-system vmlinux
```

The RAM starts at address 0, and its first 64 KiB hold the structures of the
start. The machine has the devices of a PC at their usual ports: two 8259
interrupt controllers, an 8254 timer, a real-time clock that starts in 1970, and
a 16550 serial port at `0x3f8` with the interrupt 4. It has no APIC, ACPI, PCI,
or device tree. The time-stamp counter has a frequency of 1 GHz and counts
instructions. A program ends the run by writing its exit status to the port
`0xf4`, or by halting with interrupts disabled, as Linux does when it powers
off.

The processor has the features of `spec/x86_64/system.yaml`. Leaving 64-bit
mode, which includes running a 32-bit program, single stepping, and enabling a
hardware breakpoint end the run with an error.

## Checks

`--c-checks=N` adds a program that compares the C model with the interpreter on
random inputs, which is the way to find disagreements between the C backend
and the specification.

## SMT-LIB relations

The SMT-LIB output is described in [SMT.md](SMT.md).
