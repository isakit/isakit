//===- cuts.c - Cuts of the RISC-V system runtime -------------------------===//
//
// Defines the cuts of spec/riscv/system-roots.yaml other than those of
// address translation: the physical memory accesses and their checks, the
// reservation of LR and SC, the entropy source, and the ends of instructions
// that do not retire. A cut that only some instructions have is present only
// when the model has it.
//
//===----------------------------------------------------------------------===//

#include "system.h"

#include <stdlib.h>
#include <string.h>

struct trap last_trap;

// The access fault of an access.
static isakit_e_ExceptionType access_fault(isakit_e_MemoryAccessType access) {
  switch (access) {
  case ISAKIT_MemoryAccessType_InstructionFetch:
    return ISAKIT_ExceptionType_E_Fetch_Access_Fault;
  case ISAKIT_MemoryAccessType_Load:
  case ISAKIT_MemoryAccessType_LoadReserved:
  case ISAKIT_MemoryAccessType_LoadExecute:
    return ISAKIT_ExceptionType_E_Load_Access_Fault;
  default:
    return ISAKIT_ExceptionType_E_SAMO_Access_Fault;
  }
}

// The arguments are the access, the page-based memory type, the privilege,
// the physical address, the width in bytes, and the flags aq, rl, and
// whether the access reserves, and the result is the value read. Only loads
// of data reach a device, and not the reads of a page table. A little-endian
// host stores the value as RISC-V does.
ISAKIT_CUT_mem_read {
  (void)s, (void)a1, (void)a2, (void)a5, (void)a6, (void)a7;
  typeof(isakit_cut_mem_read(s, a0, a1, a2, a3, a4, a5, a6, a7)) r = {};
  uint64_t address = (uint64_t)a3.Physaddr;
  unsigned width = (unsigned)a4;
  if (width > sizeof r.Ok)
    fatal("a read of %u bytes", width);
  uint64_t value = 0;
  const void *ram = ram_pointer(address, width);
  int data = a0.tag == ISAKIT_MemoryAccessType_Load &&
             a0.Load == ISAKIT_mem_payload_Data;
  if (ram) {
    memcpy(&value, ram, width);
  } else if (!data || !device_read(address, width, &value)) {
    r.tag = ISAKIT_result_Err;
    r.Err.f0 = a3;
    r.Err.f1.tag = access_fault(a0.tag);
    return r;
  }
  r.tag = ISAKIT_result_Ok;
  r.Ok = value;
  return r;
}

// Announces a write of a width in bytes at a physical address for an access.
// The model translates only the first byte of an atomic, so a misaligned one,
// which may cross into another page, faults. mem_write_value checks the rest.
ISAKIT_CUT_mem_write_ea {
  (void)s, (void)a2, (void)a4, (void)a5, (void)a6, (void)a7;
  typeof(isakit_cut_mem_write_ea(s, a0, a1, a2, a3, a4, a5, a6, a7)) r = {};
  if (a3.tag == ISAKIT_MemoryAccessType_Atomic &&
      (uint64_t)a0.Physaddr % (unsigned)a1) {
    r.tag = ISAKIT_result_Err;
    r.Err.f0 = a0;
    r.Err.f1.tag = access_fault(a3.tag);
    return r;
  }
  r.tag = ISAKIT_result_Ok;
  return r;
}

// The arguments are the physical address, the width in bytes, the value, the
// privilege, the access, the page-based memory type, and the flags aq, rl,
// and whether the write is conditional, and the result is whether the write
// happened. Only stores of data reach a device, and not the updates of a page
// table.
ISAKIT_CUT_mem_write_value {
  (void)s, (void)a3, (void)a5, (void)a6, (void)a7, (void)a8;
  typeof(isakit_cut_mem_write_value(s, a0, a1, a2, a3, a4, a5, a6, a7,
                                    a8)) r = {};
  uint64_t address = (uint64_t)a0.Physaddr;
  unsigned width = (unsigned)a1;
  if (width > sizeof a2)
    fatal("a write of %u bytes", width);
  void *ram = ram_pointer(address, width);
  int data = a4.tag == ISAKIT_MemoryAccessType_Store &&
             a4.Store == ISAKIT_mem_payload_Data;
  if (ram) {
    memcpy(ram, &a2, width);
    htif_written(address, width);
  } else if (!data || width > 8 ||
             !device_write(address, width, (uint64_t)a2)) {
    r.tag = ISAKIT_result_Err;
    r.Err.f0 = a0;
    r.Err.f1.tag = access_fault(a4.tag);
    return r;
  }
  r.tag = ISAKIT_result_Ok;
  r.Ok = 1;
  return r;
}

#ifdef ISAKIT_CUT_pmaCheck
// The arguments are the physical address, the width in bytes, the access,
// the page-based memory type, and whether the access reserves. RAM allows
// every access, which may be split, and a device allows only the management
// of its cache blocks among the accesses that the check comes before.
ISAKIT_CUT_pmaCheck {
  (void)s, (void)a3, (void)a4;
  typeof(isakit_cut_pmaCheck(s, a0, a1, a2, a3, a4)) r = {};
  uint64_t address = (uint64_t)a0.Physaddr;
  int manages = a2.tag == ISAKIT_MemoryAccessType_CacheAccess &&
                a2.CacheAccess.tag == ISAKIT_cacheop_CB_manage;
  if (!ram_pointer(address, (uint64_t)a1) &&
      !(manages && device_contains(address, (uint64_t)a1))) {
    r.tag = ISAKIT_result_Err;
    r.Err.tag = access_fault(a2.tag);
    return r;
  }
  r.tag = ISAKIT_result_Ok;
  r.Ok.splittable = ISAKIT_Splittability_CanSplit;
  r.Ok.granule_size_exp = 12;
  return r;
}
#endif

// The arguments are the access, the virtual and physical addresses of the
// access, and the physical address that faulted, and the result is the
// virtual address that faulted, at the same offset within the page.
ISAKIT_CUT_exception_vaddr {
  (void)s, (void)a0;
  return (uint64_t)a1.Virtaddr +
         ((uint64_t)a3.Physaddr - (uint64_t)a2.Physaddr);
}

static int reservation_valid;
static uint64_t reservation_address;

#ifdef ISAKIT_CUT_load_reservation
ISAKIT_CUT_load_reservation {
  (void)s, (void)a1;
  reservation_valid = 1;
  reservation_address = (uint64_t)a0;
  return (typeof(isakit_cut_load_reservation(s, a0, a1))){};
}
#endif

#ifdef ISAKIT_CUT_match_reservation
ISAKIT_CUT_match_reservation {
  (void)s;
  return reservation_valid && reservation_address == (uint64_t)a0;
}
#endif

ISAKIT_CUT_cancel_reservation {
  (void)s, (void)a0;
  reservation_valid = 0;
  return (typeof(isakit_cut_cancel_reservation(s, a0))){};
}

#ifdef ISAKIT_CUT_get_16_random_bits
ISAKIT_CUT_get_16_random_bits {
  (void)s, (void)a0;
  return (unsigned)rand() & 0xffff;
}
#endif

// The hart has no PMP entries.
ISAKIT_CUT_reset_pmp {
  (void)s, (void)a0;
  return (typeof(isakit_cut_reset_pmp(s, a0))){};
}

ISAKIT_CUT_isakit_trap {
  (void)s;
  last_trap.cause = (unsigned)a0;
  last_trap.value = (uint64_t)a1;
}

ISAKIT_CUT_isakit_unretired { (void)s, (void)a0; }

ISAKIT_CUT_isakit_model_error { (void)s, (void)a0; }

#ifdef ISAKIT_CUT_isakit_wait
ISAKIT_CUT_isakit_wait { (void)s, (void)a0; }
#endif
