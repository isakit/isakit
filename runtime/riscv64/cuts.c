//===- cuts.c - Cuts of the RISC-V user-mode runtime ----------------------===//
//
// Defines the cuts of spec/riscv/user.yaml: the physical memory accesses on
// the guest address space, where a physical address is the virtual address
// since translation is bare, the PMA check and the address of an exception,
// the reservation of LR and SC, the entropy source, and the ends of
// instructions that trap or that the model rejects. Each definition is
// present only when the model has the cut, and returns a value of the type
// of the cut, which the generated header names.
//
//===----------------------------------------------------------------------===//

#include "riscv64.h"

#include <stdlib.h>
#include <string.h>

struct guest_trap last_trap;

static int reservation_valid;
static uint64_t reservation_address;

void reservation_clear(void) { reservation_valid = 0; }

// The value of an access has the type of the widest access of the model, and
// a little-endian host stores it as RISC-V does, with the bytes of a narrower
// access at its start.
static void check_width(uint64_t width, size_t size) {
  if (width > size)
    fatal("memory access of %llu bytes", (unsigned long long)width);
}

#ifdef ISAKIT_CUT_mem_read
// The arguments are the access, the page-based memory type, the privilege,
// the physical address, the width in bytes, and the flags aq, rl, and
// whether the access reserves, and the result is the value read.
ISAKIT_CUT_mem_read {
  (void)s;
  (void)a0;
  (void)a1;
  (void)a2;
  (void)a5;
  (void)a6;
  (void)a7;
  typeof(isakit_cut_mem_read(s, a0, a1, a2, a3, a4, a5, a6, a7)) r = {};
  check_width((uint64_t)a4, sizeof(r.Ok));
  memcpy(&r.Ok, guest_pointer(a3.Physaddr, (uint64_t)a4), (size_t)a4);
  r.tag = ISAKIT_result_Ok;
  return r;
}
#endif

#ifdef ISAKIT_CUT_mem_write_ea
// Announces a write, which the guest address space needs no preparation for.
ISAKIT_CUT_mem_write_ea {
  (void)s;
  (void)a0;
  (void)a1;
  (void)a2;
  (void)a3;
  (void)a4;
  (void)a5;
  (void)a6;
  (void)a7;
  typeof(isakit_cut_mem_write_ea(s, a0, a1, a2, a3, a4, a5, a6, a7)) r = {};
  r.tag = ISAKIT_result_Ok;
  return r;
}
#endif

#ifdef ISAKIT_CUT_mem_write_value
// The arguments are the physical address, the width in bytes, the value, the
// privilege, the access, the page-based memory type, and the flags aq, rl,
// and whether the write is conditional, and the result is whether the write
// happened.
ISAKIT_CUT_mem_write_value {
  (void)s;
  (void)a3;
  (void)a4;
  (void)a5;
  (void)a6;
  (void)a7;
  (void)a8;
  typeof(isakit_cut_mem_write_value(s, a0, a1, a2, a3, a4, a5, a6, a7,
                                    a8)) r = {};
  check_width((uint64_t)a1, sizeof(a2));
  memcpy(guest_pointer(a0.Physaddr, (uint64_t)a1), &a2, (size_t)a1);
  r.tag = ISAKIT_result_Ok;
  r.Ok = 1;
  return r;
}
#endif

#ifdef ISAKIT_CUT_pmaCheck
// Every address of the guest is ordinary memory, whose accesses may be split.
ISAKIT_CUT_pmaCheck {
  (void)s;
  (void)a0;
  (void)a1;
  (void)a2;
  (void)a3;
  (void)a4;
  typeof(isakit_cut_pmaCheck(s, a0, a1, a2, a3, a4)) r = {};
  r.tag = ISAKIT_result_Ok;
  r.Ok.splittable = ISAKIT_Splittability_CanSplit;
  r.Ok.granule_size_exp = 12;
  return r;
}
#endif

#ifdef ISAKIT_CUT_exception_vaddr
// The arguments are the access, the virtual and physical addresses of the
// access, and the physical address that faulted, and the result is the
// virtual address that faulted, at the same offset since translation is bare.
ISAKIT_CUT_exception_vaddr {
  (void)s;
  (void)a0;
  return (uint64_t)a1.Virtaddr +
         ((uint64_t)a3.Physaddr - (uint64_t)a2.Physaddr);
}
#endif

#ifdef ISAKIT_CUT_load_reservation
ISAKIT_CUT_load_reservation {
  (void)s;
  (void)a1;
  reservation_valid = 1;
  reservation_address = (uint64_t)a0;
  typeof(isakit_cut_load_reservation(s, a0, a1)) r = {};
  return r;
}
#endif

#ifdef ISAKIT_CUT_match_reservation
ISAKIT_CUT_match_reservation {
  (void)s;
  return reservation_valid && reservation_address == (uint64_t)a0;
}
#endif

#ifdef ISAKIT_CUT_cancel_reservation
ISAKIT_CUT_cancel_reservation {
  (void)s;
  (void)a0;
  reservation_valid = 0;
  typeof(isakit_cut_cancel_reservation(s, a0)) r = {};
  return r;
}
#endif

#ifdef ISAKIT_CUT_get_16_random_bits
ISAKIT_CUT_get_16_random_bits {
  (void)s;
  (void)a0;
  return (unsigned)rand() & 0xffff;
}
#endif

#ifdef ISAKIT_CUT_isakit_trap
ISAKIT_CUT_isakit_trap {
  (void)s;
  last_trap.cause = (unsigned)a0;
  last_trap.value = (uint64_t)a1;
}
#endif

#ifdef ISAKIT_CUT_isakit_model_error
ISAKIT_CUT_isakit_model_error {
  (void)s;
  (void)a0;
}
#endif

#ifdef ISAKIT_CUT_isakit_unretired
ISAKIT_CUT_isakit_unretired {
  (void)s;
  (void)a0;
}
#endif

#ifdef ISAKIT_CUT_isakit_wait
ISAKIT_CUT_isakit_wait {
  (void)s;
  (void)a0;
}
#endif
