//===- cuts.c - Cuts of the x86-64 system runtime -------------------------===//
//
// Defines the cuts of spec/x86_64/system-roots.yaml apart from the
// floating-point operations: the accesses to linear and physical memory, the
// invalidation of cached translations, the I/O ports, the time-stamp counter,
// CPUID, and HLT. Each definition is present only when the model has the cut.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#include "../x86_64/cpuid.h"

#include <string.h>

// The mode of an access, from the arguments of its cut.
#define MODE(is_user, is_implicit)                                             \
  ((is_user) ? AS_USER : (is_implicit) ? IMPLICIT : AS_SUPERVISOR)

// The arguments are the address, the size in bits, whether the access is that
// of the user, whether it is implicit, and whether a write follows or the
// value.
#define READ_LINEAR(N)                                                         \
  ISAKIT_CUT_X86__Read_Linear_##N {                                            \
    (void)a1;                                                                  \
    isakit_b##N value = 0;                                                     \
    load(s, &value, (uint64_t)a0, N / 8, a4 ? STORE : LOAD, MODE(a2, a3));     \
    return value;                                                              \
  }

#define WRITE_LINEAR(N)                                                        \
  ISAKIT_CUT_X86__Write_Linear_##N {                                           \
    (void)a1;                                                                  \
    store(s, &a4, (uint64_t)a0, N / 8, MODE(a2, a3));                          \
  }

#ifdef ISAKIT_CUT_X86__Read_Linear_8
READ_LINEAR(8)
#endif
#ifdef ISAKIT_CUT_X86__Read_Linear_16
READ_LINEAR(16)
#endif
#ifdef ISAKIT_CUT_X86__Read_Linear_32
READ_LINEAR(32)
#endif
#ifdef ISAKIT_CUT_X86__Read_Linear_64
READ_LINEAR(64)
#endif
#ifdef ISAKIT_CUT_X86__Read_Linear_80
READ_LINEAR(80)
#endif
#ifdef ISAKIT_CUT_X86__Read_Linear_128
READ_LINEAR(128)
#endif
#ifdef ISAKIT_CUT_X86__Read_Linear_256
READ_LINEAR(256)
#endif
#ifdef ISAKIT_CUT_X86__Read_Linear_512
READ_LINEAR(512)
#endif
#ifdef ISAKIT_CUT_X86__Write_Linear_8
WRITE_LINEAR(8)
#endif
#ifdef ISAKIT_CUT_X86__Write_Linear_16
WRITE_LINEAR(16)
#endif
#ifdef ISAKIT_CUT_X86__Write_Linear_32
WRITE_LINEAR(32)
#endif
#ifdef ISAKIT_CUT_X86__Write_Linear_64
WRITE_LINEAR(64)
#endif
#ifdef ISAKIT_CUT_X86__Write_Linear_80
WRITE_LINEAR(80)
#endif
#ifdef ISAKIT_CUT_X86__Write_Linear_128
WRITE_LINEAR(128)
#endif
#ifdef ISAKIT_CUT_X86__Write_Linear_256
WRITE_LINEAR(256)
#endif
#ifdef ISAKIT_CUT_X86__Write_Linear_512
WRITE_LINEAR(512)
#endif

#ifdef ISAKIT_CUT_X86__Check_Linear
ISAKIT_CUT_X86__Check_Linear {
  check_access(s, (uint64_t)a0, (unsigned)a1 / 8, a4 ? STORE : LOAD,
               MODE(a2, a3));
}
#endif

// The paging structures.
ISAKIT_CUT_X86__Read_Physical_64 {
  (void)s, (void)a1;
  return read_entry((uint64_t)a0);
}

ISAKIT_CUT_X86__Write_Physical_8 {
  (void)s, (void)a1;
  uint8_t *ram = ram_pointer((uint64_t)a0, 1);
  if (ram)
    *ram = (uint8_t)a2;
}

ISAKIT_CUT_Triple_Fault_Shutdown {
  (void)s;
  fatal("triple fault");
}

#ifdef ISAKIT_CUT_TLB__Invalidate_All_Entries
ISAKIT_CUT_TLB__Invalidate_All_Entries {
  (void)s;
  tlb_flush(a0);
}
#endif

#ifdef ISAKIT_CUT_TLB__Invalidate_By_PCID
ISAKIT_CUT_TLB__Invalidate_By_PCID {
  (void)s, (void)a0;
  tlb_flush(a1);
}
#endif

#ifdef ISAKIT_CUT_TLB__Invalidate_By_PCID_And_Address
ISAKIT_CUT_TLB__Invalidate_By_PCID_And_Address {
  (void)s, (void)a0, (void)a2;
  tlb_flush_page((uint64_t)a1);
}
#endif

#ifdef ISAKIT_CUT_Instr_HLT
ISAKIT_CUT_Instr_HLT {
  (void)s;
  halted = true;
}
#endif

#ifdef ISAKIT_CUT_Read_Time_Stamp_Counter
ISAKIT_CUT_Read_Time_Stamp_Counter {
  (void)s;
  return now + tsc_offset;
}
#endif

#ifdef ISAKIT_CUT_X86__Write_Time_Stamp_Counter
ISAKIT_CUT_X86__Write_Time_Stamp_Counter {
  (void)s;
  tsc_offset = (uint64_t)a0 - now;
}
#endif

// The devices have registers of a byte, which a wider access reaches at
// consecutive ports.
#define IO_READ(N)                                                             \
  ISAKIT_CUT_IO_Read_##N {                                                     \
    (void)s, (void)a1;                                                         \
    uint32_t value = 0;                                                        \
    for (unsigned i = 0; i < N / 8; ++i)                                       \
      value |= (uint32_t)port_read((uint16_t)(a0 + i)) << 8 * i;               \
    return (isakit_b##N)value;                                                 \
  }

#define IO_WRITE(N)                                                            \
  ISAKIT_CUT_IO_Write_##N {                                                    \
    (void)s, (void)a1;                                                         \
    for (unsigned i = 0; i < N / 8; ++i)                                       \
      port_write((uint16_t)(a0 + i), (uint8_t)(a2 >> 8 * i));                  \
  }

#ifdef ISAKIT_CUT_IO_Read_8
IO_READ(8)
#endif
#ifdef ISAKIT_CUT_IO_Read_16
IO_READ(16)
#endif
#ifdef ISAKIT_CUT_IO_Read_32
IO_READ(32)
#endif
#ifdef ISAKIT_CUT_IO_Write_8
IO_WRITE(8)
#endif
#ifdef ISAKIT_CUT_IO_Write_16
IO_WRITE(16)
#endif
#ifdef ISAKIT_CUT_IO_Write_32
IO_WRITE(32)
#endif

#ifdef ISAKIT_CUT_Get_CPUID_Value
// The features of spec/x86_64/system.yaml: CX16 in ECX of leaf 1, FPU, DE, PSE,
// TSC, MSR, PAE, CX8, PGE, CMOV, PAT, MMX, FXSR, SSE, and SSE2 in EDX, and
// FSGSBASE, SMEP, and SMAP in EBX of leaf 7.
static const struct cpuid_features features = {
    .leaf1_ecx = 0x00002000,
    .leaf1_edx = 0x0781a17d,
    .leaf7_ebx = 0x00100081,
    .tsc_frequency = TIMEBASE,
};

ISAKIT_CUT_Get_CPUID_Value {
  (void)s;
  struct cpuid c = cpuid(&features, (uint32_t)a0, (uint32_t)a1);
  typeof(isakit_cut_Get_CPUID_Value(s, a0, a1)) r = {};
  r.f0 = c.r[0];
  r.f1 = c.r[1];
  r.f2 = c.r[2];
  r.f3 = c.r[3];
  return r;
}
#endif
