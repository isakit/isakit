//===- cuts.c - Cuts of the AArch64 system runtime ------------------------===//
//
// Defines the cuts of spec/aarch64/system-roots.yaml: the accesses to virtual
// and physical memory, the exclusive monitor, the entry of exceptions, the
// invalidation of TLB entries, and the hints that the processor follows. The
// registers of the GIC CPU interface are in gic.c. A cut that only some
// instructions have is present only when the model has it.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#include <stdlib.h>
#include <string.h>

// The access of an access descriptor. The parts of a pair are aligned
// separately, except in an exclusive access.
#define ACCESS(address, size, accdesc)                                         \
  ((struct access){                                                            \
      .el = (unsigned)(accdesc).el,                                            \
      .exclusive = (accdesc).exclusive,                                        \
      .ordered = (accdesc).acqsc || (accdesc).acqpc || (accdesc).relsc,        \
      .aligned = (uint64_t)(address) %                                         \
                     ((accdesc).ispair && !(accdesc).exclusive ? (size) / 2    \
                                                               : (size)) ==    \
                 0})

#define MEM_READ(N)                                                            \
  ISAKIT_CUT_Mem_##N {                                                         \
    isakit_b##N value;                                                         \
    load(s, &value, (uint64_t)a0, N / 8, ACCESS(a0, N / 8, a1));               \
    return value;                                                              \
  }

#define MEM_WRITE(N)                                                           \
  ISAKIT_CUT_Mem_set_##N {                                                     \
    store(s, &a0, (uint64_t)a1, N / 8, ACCESS(a1, N / 8, a2));                 \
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

#define ATOMIC_POINTER(s, address, size, accdesc)                              \
  atomic_pointer(s, (uint64_t)(address), ACCESS(address, size, accdesc))
#include "../aarch64/atomic.h"

#ifdef ISAKIT_CUT_AArch64_DataMemZero
// The arguments are the operand of DC ZVA, the address of the block, the
// access descriptor, and the size of the block.
ISAKIT_CUT_AArch64_DataMemZero {
  unsigned size = (unsigned)a3;
  memset(zero_pointer(s, (uint64_t)a0, (uint64_t)a1, ACCESS(a1, size, a2)), 0,
         size);
}
#endif

// The reads of translation tables, which only reach memory.
ISAKIT_CUT_isakit_read_physical_64 {
  (void)s;
  typeof(isakit_cut_isakit_read_physical_64(s, a0, a1)) r = {};
  const void *ram = memory_pointer((uint64_t)a0, 8, a1);
  if (ram) {
    r.f0 = 1;
    memcpy(&r.f1, ram, 8);
    walk_found_block |= ((uint64_t)r.f1 & 3) == 1;
  }
  return r;
}

// The exclusive monitor, which marks the address of the last load-exclusive.
// The processor is the only one that accesses the memory.
static int monitor_valid;
static uint64_t monitor_address;

void monitor_clear(void) { monitor_valid = 0; }

#ifdef ISAKIT_CUT_AArch64_SetExclusiveMonitors
ISAKIT_CUT_AArch64_SetExclusiveMonitors {
  (void)s, (void)a1, (void)a2;
  monitor_valid = 1;
  monitor_address = (uint64_t)a0;
}
#endif

#ifdef ISAKIT_CUT_AArch64_ExclusiveMonitorsPass
// A store-exclusive to another address fails without a translation, and one
// that may succeed raises its exception first.
ISAKIT_CUT_AArch64_ExclusiveMonitorsPass {
  uint64_t address = (uint64_t)a0;
  unsigned size = (unsigned)a1;
  struct access access = ACCESS(address, size, a2);
  int pass = monitor_valid && monitor_address == address;
  if (pass || !access.aligned)
    check_store(s, address, size, access);
  monitor_valid = 0;
  return pass;
}
#endif

#ifdef ISAKIT_CUT_ClearExclusiveLocal
ISAKIT_CUT_ClearExclusiveLocal {
  (void)s, (void)a0;
  monitor_clear();
}
#endif

ISAKIT_CUT_GenPARTID { return (typeof(isakit_cut_GenPARTID(s, a0, a1))){}; }

// The arguments are the target Exception level, the exception record, the
// preferred return address, and the offset in the vector table. No register of
// the model reports a physical address.
ISAKIT_CUT_AArch64_TakeException {
  (void)s;
  exception_level = (unsigned)a0;
  exception = (struct isakit_root_take_exception_args){
      .preferred_exception_return = a2,
      .vect_offset_in = a3,
      .exception_in_exceptype = a1.exceptype,
      .exception_in_syndrome_iss = a1.syndrome.iss,
      .exception_in_syndrome_iss2 = a1.syndrome.iss2,
      .exception_in_vaddress = a1.vaddress,
      .exception_in_ipavalid = a1.ipavalid,
      .exception_in_ipaddress = a1.ipaddress,
  };
}

#ifdef ISAKIT_CUT_ThisInstr
ISAKIT_CUT_ThisInstr {
  (void)s;
  return current_instruction;
}
#endif

#ifdef ISAKIT_CUT_LSInstructionSyndrome
// Describes the load or store of a general-purpose register that a second stage
// fault stopped, so that a hypervisor can emulate it: bit 10 when the
// description is valid, the size, whether a load extends the sign, the
// register, whether it has 64 bits, and whether the access is ordered. An
// access with writeback, of a pair, or of an exclusive has no description.
ISAKIT_CUT_LSInstructionSyndrome {
  (void)s;
  uint32_t instr = current_instruction;
  unsigned size = instr >> 30, opc = instr >> 22 & 3, form = instr >> 10 & 3;
  unsigned signs = opc >> 1, wide = signs ? opc == 2 : size == 3, ordered = 0;
  if ((instr & 0x3f000000) == 0x39000000) {
    // An unsigned offset.
  } else if ((instr & 0x3f200000) == 0x38000000) {
    // An unscaled offset, or an unprivileged access.
    if (form & 1)
      return 0;
  } else if ((instr & 0x3f200c00) == 0x38200800) {
    // A register offset.
  } else if ((instr & 0x3f200c00) == 0x19000000) {
    // LDAPUR and STLUR.
    ordered = 1;
  } else if ((instr & 0x3f000000) == 0x18000000) {
    // A literal, whose upper bits are 0 or 1 for a load of 4 or 8 bytes, and 2
    // for a load of 4 bytes that extends the sign to 64 bits.
    signs = size == 2;
    wide = size != 0;
    size = size == 1 ? 3 : 2;
  } else if ((instr & 0x3fa00000) == 0x08800000 ||
             (instr & 0x3ffffc00) == 0x38bfc000) {
    // LDAR, STLR, and LDAPR.
    signs = 0;
    wide = size == 3;
    ordered = 1;
  } else {
    return 0;
  }
  return (isakit_b11)(1 << 10 | size << 8 | signs << 7 | (instr & 31) << 2 |
                      wide << 1 | ordered);
}
#endif

#ifdef ISAKIT_CUT_Hint_Branch
ISAKIT_CUT_Hint_Branch {
  (void)s, (void)a0;
  branch_taken = 1;
}
#endif

#ifdef ISAKIT_CUT_AArch64_InterruptPending
// A pending interrupt makes a WFI do nothing, whether PSTATE masks it or not.
ISAKIT_CUT_AArch64_InterruptPending {
  (void)s;
  return interrupt_pending();
}
#endif

#ifdef ISAKIT_CUT_EnterLowPowerState
ISAKIT_CUT_EnterLowPowerState {
  (void)s;
  wait_requested = 1;
}
#endif

#ifdef ISAKIT_CUT_TLBI
ISAKIT_CUT_TLBI {
  (void)s;
  if (a0.op == ISAKIT_TLBIOp_VA || a0.op == ISAKIT_TLBIOp_VAA)
    tlb_flush_page((uint64_t)a0.address);
  else
    tlb_flush();
}
#endif

#ifdef ISAKIT_CUT_CACHE_OP
// The machine has no caches.
ISAKIT_CUT_CACHE_OP { (void)s, (void)a0; }
#endif

#ifdef ISAKIT_CUT_isakit_random
// A sequence that is the same in every run.
ISAKIT_CUT_isakit_random {
  (void)s, (void)a0;
  typeof(isakit_cut_isakit_random(s, a0)) r = {.f0 = 1};
  for (unsigned i = 0; i < 64; i += 16)
    r.f1 |= (isakit_b64)((unsigned)rand() >> 8 & 0xffff) << i;
  return r;
}
#endif
