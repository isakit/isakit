//===- x86_64.h - x86-64 part of the user-mode runtime ----------*- C -*-===//
//
// Declarations shared by the x86-64 parts of the user-mode runtime, which run
// a statically linked x86-64 Linux program on a model of
// spec/x86_64/linux-user.yaml.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_X86_64_H
#define ISAKIT_X86_64_H

#include "../common/user.h"

// The features that CPUID leaf 1 reports in EDX, the instructions of the
// linux-user configuration, which the auxiliary vector reports as AT_HWCAP:
// FPU, TSC, CX8, CMOV, MMX, FXSR, SSE, and SSE2.
#define GUEST_CPUID_1_EDX UINT32_C(0x07808111)

// The kinds of events that a root raises through its cuts, which the step
// loop serves after the root returns.
enum guest_event_kind {
  GUEST_EVENT_NONE,
  GUEST_EVENT_SYSCALL,
  GUEST_EVENT_EXCEPTION,
  GUEST_EVENT_INTERRUPT,
};

// The first event that the last root raised, with the vector, the error code,
// and the linear address of an exception, or the vector of a software
// interrupt.
struct guest_event {
  enum guest_event_kind kind;
  unsigned vector;
  uint32_t error_code;
  uint64_t address;
};

extern struct guest_event last_event;

// Reads and writes size bytes of guest memory, at most 8, in little-endian
// order on a host of either endianness.
uint64_t guest_load(uint64_t address, unsigned size);
void guest_store(uint64_t address, uint64_t value, unsigned size);

// The bases of the FS and GS segments, which arch_prctl sets.
uint64_t guest_fs_base(void);
void guest_set_fs_base(uint64_t base);
uint64_t guest_gs_base(void);
void guest_set_gs_base(uint64_t base);

// Serves the x86-64 system calls whose numbers or structures differ from the
// generic ones.
int x86_64_syscall(uint64_t *number, uint64_t *args, int64_t *result);

#endif // ISAKIT_X86_64_H
