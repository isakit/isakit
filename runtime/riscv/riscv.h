//===- riscv.h - RISC-V part of the user-mode runtime -----------*- C -*-===//
//
// Declarations shared by the RISC-V parts of the user-mode runtime, which run
// a statically linked RV64 Linux program on a model of spec/riscv/user.yaml, or
// an RV32 one on a model of spec/riscv/rv32/user.yaml.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_RISCV_H
#define ISAKIT_RISCV_H

#include "../common/user.h"

// The trap that the last root took through the isakit_trap cut, with its
// exception code and trap value.
struct guest_trap {
  unsigned cause;
  uint64_t value;
};

extern struct guest_trap last_trap;

// The frequency of the time CSR, in ticks per second.
#define GUEST_TIMEBASE UINT64_C(10000000)

// Clears the reservation of LR, as Linux does on every return from a trap.
void reservation_clear(void);

// Runs the system calls that only RISC-V has, and returns -ENOSYS for the
// others.
int64_t riscv_syscall(uint64_t number, const uint64_t *args);

// Translates the system calls of RV32 that differ from those of RV64, as
// translate_syscall of struct guest_abi does.
int rv32_translate_syscall(uint64_t *number, uint64_t *args, int64_t *result);

#endif // ISAKIT_RISCV_H
