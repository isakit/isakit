//===- riscv64.h - RISC-V part of the user-mode runtime ---------*- C -*-===//
//
// Declarations shared by the RISC-V parts of the user-mode runtime, which run
// a statically linked RV64 Linux program on a model of
// spec/riscv/user.yaml.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_RISCV64_H
#define ISAKIT_RISCV64_H

#include "../common/user.h"

// The trap that the last root took through the isakit_trap cut, with its
// exception code and trap value.
struct guest_trap {
  unsigned cause;
  uint64_t value;
};

extern struct guest_trap last_trap;

// Clears the reservation of LR, as Linux does on every return from a trap.
void reservation_clear(void);

#endif // ISAKIT_RISCV64_H
