//===- cuts.c - Cuts of the user-mode runtime -----------------------------===//
//
// Defines the cuts of a model of user code: memory accesses on the guest
// address space, atomic operations, a single exclusive monitor, exception
// entry, branches, and the System registers and System instructions that
// Linux makes available at EL0. Each definition is present only when the
// model has the cut.
//
//===----------------------------------------------------------------------===//

#include "aarch64.h"

#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>

struct guest_exception last_exception;
int branch_taken;
int undefined_system;

static int monitor_valid;
static uint64_t monitor_address;

// Linux sets TBI0 in TCR_EL1, so the top byte of an address at EL0 is a tag
// that translation ignores. The cuts receive virtual addresses with their
// tags.
static uint64_t untag(uint64_t address) {
  return address & ((UINT64_C(1) << 56) - 1);
}

static void load(void *to, uint64_t address, uint64_t size) {
  memcpy(to, guest_pointer(untag(address), size), size);
}

static void store(uint64_t address, const void *from, uint64_t size) {
  memcpy(guest_pointer(untag(address), size), from, size);
}

#define MEM_READ(N)                                                            \
  ISAKIT_CUT_Mem_##N {                                                         \
    (void)s;                                                                   \
    (void)a1;                                                                  \
    isakit_b##N value;                                                         \
    load(&value, a0, N / 8);                                                   \
    return value;                                                              \
  }

#define MEM_WRITE(N)                                                           \
  ISAKIT_CUT_Mem_set_##N {                                                     \
    (void)s;                                                                   \
    (void)a2;                                                                  \
    store(a1, &a0, N / 8);                                                     \
  }

// The arguments are the address, the value to compare with, the operand, and
// the access descriptor, and the result is the value before the operation.
#define MEM_ATOMIC(N)                                                          \
  ISAKIT_CUT_MemAtomic_##N {                                                   \
    (void)s;                                                                   \
    isakit_b##N old, value = a2;                                               \
    load(&old, a0, N / 8);                                                     \
    signed _BitInt(N) sold = (signed _BitInt(N))old;                           \
    signed _BitInt(N) sa2 = (signed _BitInt(N))a2;                             \
    switch (a3.modop) {                                                        \
    case ISAKIT_MemAtomicOp_ADD:                                               \
      value = old + a2;                                                        \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_BIC:                                               \
      value = old & ~a2;                                                       \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_EOR:                                               \
      value = old ^ a2;                                                        \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_ORR:                                               \
      value = old | a2;                                                        \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_SMAX:                                              \
      value = sold > sa2 ? old : a2;                                           \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_SMIN:                                              \
      value = sold < sa2 ? old : a2;                                           \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_UMAX:                                              \
      value = old > a2 ? old : a2;                                             \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_UMIN:                                              \
      value = old < a2 ? old : a2;                                             \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_SWP:                                               \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_CAS:                                               \
      value = old == a1 ? a2 : old;                                            \
      break;                                                                   \
    default:                                                                   \
      fatal("unsupported atomic operation %d", (int)a3.modop);                 \
    }                                                                          \
    store(a0, &value, N / 8);                                                  \
    return old;                                                                \
  }

#ifdef ISAKIT_CUT_Mem_8
MEM_READ(8)
#endif
#ifdef ISAKIT_CUT_Mem_16
MEM_READ(16)
#endif
#ifdef ISAKIT_CUT_Mem_32
MEM_READ(32)
#endif
#ifdef ISAKIT_CUT_Mem_64
MEM_READ(64)
#endif
#ifdef ISAKIT_CUT_Mem_128
MEM_READ(128)
#endif
#ifdef ISAKIT_CUT_Mem_256
MEM_READ(256)
#endif
#ifdef ISAKIT_CUT_Mem_set_8
MEM_WRITE(8)
#endif
#ifdef ISAKIT_CUT_Mem_set_16
MEM_WRITE(16)
#endif
#ifdef ISAKIT_CUT_Mem_set_32
MEM_WRITE(32)
#endif
#ifdef ISAKIT_CUT_Mem_set_64
MEM_WRITE(64)
#endif
#ifdef ISAKIT_CUT_Mem_set_128
MEM_WRITE(128)
#endif
#ifdef ISAKIT_CUT_Mem_set_256
MEM_WRITE(256)
#endif
#ifdef ISAKIT_CUT_MemAtomic_8
MEM_ATOMIC(8)
#endif
#ifdef ISAKIT_CUT_MemAtomic_16
MEM_ATOMIC(16)
#endif
#ifdef ISAKIT_CUT_MemAtomic_32
MEM_ATOMIC(32)
#endif
#ifdef ISAKIT_CUT_MemAtomic_64
MEM_ATOMIC(64)
#endif
#ifdef ISAKIT_CUT_MemAtomic_128
MEM_ATOMIC(128)
#endif

#ifdef ISAKIT_CUT_AArch64_SetExclusiveMonitors
ISAKIT_CUT_AArch64_SetExclusiveMonitors {
  (void)s;
  (void)a1;
  (void)a2;
  monitor_valid = 1;
  monitor_address = untag(a0);
}
#endif

#ifdef ISAKIT_CUT_AArch64_ExclusiveMonitorsPass
ISAKIT_CUT_AArch64_ExclusiveMonitorsPass {
  (void)s;
  (void)a1;
  (void)a2;
  int pass = monitor_valid && monitor_address == untag(a0);
  monitor_valid = 0;
  return pass;
}
#endif

#ifdef ISAKIT_CUT_GenPARTID
ISAKIT_CUT_GenPARTID {
  typeof(isakit_cut_GenPARTID(s, a0, a1)) none = {0};
  return none;
}
#endif

// The arguments are the target exception level, the exception record, the
// preferred return address, and the offset in the vector table. The runtime
// handles the exception once the root returns.
#ifdef ISAKIT_CUT_AArch64_TakeException
ISAKIT_CUT_AArch64_TakeException {
  (void)s;
  (void)a0;
  (void)a2;
  (void)a3;
  last_exception.type = a1.exceptype;
  last_exception.iss = a1.syndrome.iss;
  last_exception.vaddress = a1.vaddress;
}
#endif

#ifdef ISAKIT_CUT_Hint_Branch
ISAKIT_CUT_Hint_Branch {
  (void)s;
  (void)a0;
  branch_taken = 1;
}
#endif

//===----------------------------------------------------------------------===//
// System registers and System instructions
//===----------------------------------------------------------------------===//

#define SYSREG(op0, op1, crn, crm, op2)                                        \
  (((op0) << 14) | ((op1) << 11) | ((crn) << 7) | ((crm) << 3) | (op2))

enum {
  SYSREG_TPIDR_EL0 = SYSREG(3, 3, 13, 0, 2),
  SYSREG_TPIDRRO_EL0 = SYSREG(3, 3, 13, 0, 3),
  SYSREG_FPCR = SYSREG(3, 3, 4, 4, 0),
  SYSREG_FPSR = SYSREG(3, 3, 4, 4, 1),
  SYSREG_NZCV = SYSREG(3, 3, 4, 2, 0),
  SYSREG_CTR_EL0 = SYSREG(3, 3, 0, 0, 1),
  SYSREG_DCZID_EL0 = SYSREG(3, 3, 0, 0, 7),
  SYSREG_CNTFRQ_EL0 = SYSREG(3, 3, 14, 0, 0),
  SYSREG_CNTPCT_EL0 = SYSREG(3, 3, 14, 0, 1),
  SYSREG_CNTVCT_EL0 = SYSREG(3, 3, 14, 0, 2),
  SYSREG_MIDR_EL1 = SYSREG(3, 0, 0, 0, 0),
  SYSREG_RNDR = SYSREG(3, 3, 2, 4, 0),
  SYSREG_RNDRRS = SYSREG(3, 3, 2, 4, 1),
  SYSINSTR_DC_ZVA = SYSREG(1, 3, 7, 4, 1),
  SYSINSTR_DC_CVAU = SYSREG(1, 3, 7, 11, 1),
  SYSINSTR_DC_CVAC = SYSREG(1, 3, 7, 10, 1),
  SYSINSTR_DC_CIVAC = SYSREG(1, 3, 7, 14, 1),
  SYSINSTR_DC_CVAP = SYSREG(1, 3, 7, 12, 1),
  SYSINSTR_DC_CVADP = SYSREG(1, 3, 7, 13, 1),
  SYSINSTR_IC_IVAU = SYSREG(1, 3, 7, 5, 1),
};

// The bits of FPCR that spec/aarch64/linux-user.yaml leaves dynamic: AHP,
// DN, FZ, and RMode. The other bits read as zero and ignore writes, as on an
// implementation without trapping of floating-point exceptions.
#define FPCR_WRITABLE UINT64_C(0x07c00000)

#if defined(ISAKIT_STATE_PSTATE_N) && defined(ISAKIT_STATE_PSTATE_Z) &&        \
    defined(ISAKIT_STATE_PSTATE_C) && defined(ISAKIT_STATE_PSTATE_V)
#define HAVE_NZCV 1
#endif

// The registers that Linux makes available at EL0 and that the model does
// not hold.
static uint64_t tpidr_el0, tpidrro_el0;

static uint64_t counter(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000000000 + (uint64_t)t.tv_nsec;
}

#ifdef ISAKIT_CUT_AArch64_SysRegRead
ISAKIT_CUT_AArch64_SysRegRead {
  uint64_t value = 0;
  switch (SYSREG((unsigned)a0, (unsigned)a1, (unsigned)a2, (unsigned)a3,
                 (unsigned)a4)) {
  case SYSREG_TPIDR_EL0:
    value = tpidr_el0;
    break;
  case SYSREG_TPIDRRO_EL0:
    value = tpidrro_el0;
    break;
  case SYSREG_FPCR:
#ifdef ISAKIT_STATE_FPCR
    value = s->FPCR;
#endif
    break;
#ifdef ISAKIT_STATE_FPSR
  case SYSREG_FPSR:
    value = s->FPSR;
    break;
#endif
#ifdef HAVE_NZCV
  case SYSREG_NZCV:
    value = (uint64_t)s->PSTATE.N << 31 | (uint64_t)s->PSTATE.Z << 30 |
            (uint64_t)s->PSTATE.C << 29 | (uint64_t)s->PSTATE.V << 28;
    break;
#endif
  case SYSREG_CTR_EL0:
    value = UINT64_C(0x8444c004);
    break;
  case SYSREG_DCZID_EL0:
    // A block size of 64 bytes, with DC ZVA prohibited so that library code
    // clears memory with stores.
    value = 0x14;
    break;
  case SYSREG_CNTFRQ_EL0:
    value = 1000000000;
    break;
  case SYSREG_CNTPCT_EL0:
  case SYSREG_CNTVCT_EL0:
    value = counter();
    break;
  case SYSREG_MIDR_EL1:
    value = UINT64_C(0x410fd034);
    break;
#ifdef HAVE_NZCV
  // A random number from the host, with NZCV clear to report success.
  case SYSREG_RNDR:
  case SYSREG_RNDRRS:
    if (getrandom(&value, sizeof(value), 0) != sizeof(value))
      fatal("getrandom failed");
    s->PSTATE.N = 0;
    s->PSTATE.Z = 0;
    s->PSTATE.C = 0;
    s->PSTATE.V = 0;
    break;
#endif
  default:
    undefined_system = 1;
    return;
  }
  if (a5 != 31)
    guest_set_register((unsigned)a5, value);
}
#endif

#ifdef ISAKIT_CUT_AArch64_SysRegWrite
ISAKIT_CUT_AArch64_SysRegWrite {
  uint64_t value = a5 == 31 ? 0 : guest_register((unsigned)a5);
  switch (SYSREG((unsigned)a0, (unsigned)a1, (unsigned)a2, (unsigned)a3,
                 (unsigned)a4)) {
  case SYSREG_TPIDR_EL0:
    tpidr_el0 = value;
    break;
  case SYSREG_FPCR:
#ifdef ISAKIT_STATE_FPCR
    s->FPCR = value & FPCR_WRITABLE;
#else
    if (value != 0)
      fatal("FPCR set to 0x%llx, but the model pins it to zero",
            (unsigned long long)value);
#endif
    break;
#ifdef ISAKIT_STATE_FPSR
  case SYSREG_FPSR:
    s->FPSR = value;
    break;
#endif
#ifdef HAVE_NZCV
  case SYSREG_NZCV:
    s->PSTATE.N = value >> 31 & 1;
    s->PSTATE.Z = value >> 30 & 1;
    s->PSTATE.C = value >> 29 & 1;
    s->PSTATE.V = value >> 28 & 1;
    break;
#endif
  default:
    undefined_system = 1;
    break;
  }
}
#endif

#ifdef ISAKIT_CUT_AArch64_SysInstr
ISAKIT_CUT_AArch64_SysInstr {
  (void)s;
  uint64_t value = a5 == 31 ? 0 : guest_register((unsigned)a5);
  switch (SYSREG((unsigned)a0, (unsigned)a1, (unsigned)a2, (unsigned)a3,
                 (unsigned)a4)) {
  case SYSINSTR_DC_ZVA:
    memset(guest_pointer(untag(value) & ~UINT64_C(63), 64), 0, 64);
    break;
  case SYSINSTR_DC_CVAU:
  case SYSINSTR_DC_CVAC:
  case SYSINSTR_DC_CIVAC:
  case SYSINSTR_DC_CVAP:
  case SYSINSTR_DC_CVADP:
  case SYSINSTR_IC_IVAU:
    break;
  default:
    undefined_system = 1;
    break;
  }
}
#endif
