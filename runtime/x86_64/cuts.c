//===- cuts.c - Cuts of the x86-64 user-mode runtime ----------------------===//
//
// Defines the cuts of spec/x86_64/user.yaml apart from the floating-point
// operations: the reads and writes of memory at linear addresses, which are
// guest addresses, the delivery of exceptions and software interrupts and
// SYSCALL, which the step loop serves after the root, the values that CPUID
// reports, and the time-stamp counter. The I/O ports, IRET, and the
// redirection of interrupts in virtual-8086 mode end the program. Each
// definition is present only when the model has the cut.
//
//===----------------------------------------------------------------------===//

#include "x86_64.h"

#include <string.h>
#include <time.h>

// The memory cuts take the address, the size in bits, and the value of a
// write. The value is in little-endian order in memory.
#define READ(N)                                                                \
  ISAKIT_CUT_X86__Read_Memory_##N {                                            \
    (void)s;                                                                   \
    (void)a1;                                                                  \
    const uint8_t *p = guest_pointer(a0, N / 8);                               \
    isakit_b##N value = 0;                                                     \
    for (unsigned i = 0; i < N / 8; ++i)                                       \
      value |= (isakit_b##N)p[i] << (8 * i);                                   \
    return value;                                                              \
  }

#define WRITE(N)                                                               \
  ISAKIT_CUT_X86__Write_Memory_##N {                                           \
    (void)s;                                                                   \
    (void)a1;                                                                  \
    uint8_t *p = guest_pointer(a0, N / 8);                                     \
    for (unsigned i = 0; i < N / 8; ++i)                                       \
      p[i] = (uint8_t)(a2 >> (8 * i));                                         \
  }

#ifdef ISAKIT_CUT_X86__Read_Memory_8
READ(8)
#endif
#ifdef ISAKIT_CUT_X86__Read_Memory_16
READ(16)
#endif
#ifdef ISAKIT_CUT_X86__Read_Memory_32
READ(32)
#endif
#ifdef ISAKIT_CUT_X86__Read_Memory_64
READ(64)
#endif
#ifdef ISAKIT_CUT_X86__Read_Memory_80
READ(80)
#endif
#ifdef ISAKIT_CUT_X86__Read_Memory_128
READ(128)
#endif
#ifdef ISAKIT_CUT_X86__Read_Memory_256
READ(256)
#endif
#ifdef ISAKIT_CUT_X86__Read_Memory_512
READ(512)
#endif
#ifdef ISAKIT_CUT_X86__Write_Memory_8
WRITE(8)
#endif
#ifdef ISAKIT_CUT_X86__Write_Memory_16
WRITE(16)
#endif
#ifdef ISAKIT_CUT_X86__Write_Memory_32
WRITE(32)
#endif
#ifdef ISAKIT_CUT_X86__Write_Memory_64
WRITE(64)
#endif
#ifdef ISAKIT_CUT_X86__Write_Memory_80
WRITE(80)
#endif
#ifdef ISAKIT_CUT_X86__Write_Memory_128
WRITE(128)
#endif
#ifdef ISAKIT_CUT_X86__Write_Memory_256
WRITE(256)
#endif
#ifdef ISAKIT_CUT_X86__Write_Memory_512
WRITE(512)
#endif

static void raise_event(enum guest_event_kind kind, unsigned vector,
                        uint32_t error_code, uint64_t address) {
  if (last_event.kind != GUEST_EVENT_NONE)
    return;
  last_event.kind = kind;
  last_event.vector = vector;
  last_event.error_code = error_code;
  last_event.address = address;
}

#ifdef ISAKIT_CUT_Handle_Exception
// The arguments are the vector, the linear address of a page fault, and the
// error code.
ISAKIT_CUT_Handle_Exception {
  (void)s;
  raise_event(GUEST_EVENT_EXCEPTION, (unsigned)a0, (uint32_t)a2, (uint64_t)a1);
}
#endif

#ifdef ISAKIT_CUT_Handle_Vectored_Event
// The arguments are the type of the event, the vector, the error code, and
// the address of the next instruction.
ISAKIT_CUT_Handle_Vectored_Event {
  (void)s;
  (void)a0;
  (void)a3;
  raise_event(GUEST_EVENT_INTERRUPT, (unsigned)a1, (uint32_t)a2, 0);
}
#endif

#ifdef ISAKIT_CUT_Instr_SYSCALL
ISAKIT_CUT_Instr_SYSCALL {
  (void)s;
  raise_event(GUEST_EVENT_SYSCALL, 0, 0, 0);
}
#endif

#ifdef ISAKIT_CUT_Read_Time_Stamp_Counter
// The counter counts nanoseconds of the monotonic clock of the host.
ISAKIT_CUT_Read_Time_Stamp_Counter {
  (void)s;
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  return (uint64_t)now.tv_sec * 1000000000 + (uint64_t)now.tv_nsec;
}
#endif

#ifdef ISAKIT_CUT_Get_CPUID_Value
// The values of a leaf and subleaf of CPUID, in the order EAX, EBX, ECX, and
// EDX.
struct cpuid {
  uint32_t r[4];
};

// The maximum basic and extended leaves, which a leaf between them
// replaces as the processor does.
#define MAX_BASIC_LEAF 7
#define MAX_EXTENDED_LEAF UINT32_C(0x80000008)

static uint32_t word(const char *text) {
  uint32_t w = 0;
  for (int i = 3; i >= 0; --i)
    w = w << 8 | (uint8_t)text[i];
  return w;
}

// An Intel processor of family 6 with the features of the configuration, a
// 32 KiB data cache and instruction cache, a 1 MiB second-level cache, and an
// 8 MiB third-level cache, each with lines of 64 bytes, which leaf 4
// describes.
static struct cpuid cpuid(uint32_t leaf, uint32_t subleaf) {
  static const char brand[48] = "isakit x86-64 model";
  struct cpuid c = {{0, 0, 0, 0}};
  if (leaf > MAX_BASIC_LEAF && leaf < UINT32_C(0x80000000))
    leaf = MAX_BASIC_LEAF;
  if (leaf > MAX_EXTENDED_LEAF)
    leaf = MAX_BASIC_LEAF;
  switch (leaf) {
  case 0:
    c.r[0] = MAX_BASIC_LEAF;
    c.r[1] = word("Genu");
    c.r[3] = word("ineI");
    c.r[2] = word("ntel");
    break;
  case 1:
    c.r[0] = 0x000006f6;
    c.r[1] = 0x00010800;
    c.r[3] = GUEST_CPUID_1_EDX;
    break;
  case 2:
    // One iteration, with the descriptor 0xff that refers to leaf 4.
    c.r[0] = 0x0000ff01;
    break;
  case 4: {
    // The type and level, the ways, and the sets of each cache.
    static const uint32_t caches[][3] = {
        {0x21, 8, 64}, {0x22, 8, 64}, {0x43, 16, 1024}, {0x63, 16, 8192}};
    if (subleaf < 4) {
      c.r[0] = caches[subleaf][0] | 0x100;
      c.r[1] = (caches[subleaf][1] - 1) << 22 | 63;
      c.r[2] = caches[subleaf][2] - 1;
    }
    break;
  }
  case UINT32_C(0x80000000):
    c.r[0] = MAX_EXTENDED_LEAF;
    break;
  case UINT32_C(0x80000001):
    // SYSCALL, NX, and long mode.
    c.r[3] = UINT32_C(1) << 11 | UINT32_C(1) << 20 | UINT32_C(1) << 29;
    break;
  case UINT32_C(0x80000002):
  case UINT32_C(0x80000003):
  case UINT32_C(0x80000004):
    for (int i = 0; i < 4; ++i)
      c.r[i] = word(brand + 16 * (leaf - UINT32_C(0x80000002)) + 4 * i);
    break;
  case UINT32_C(0x80000008):
    // Physical and linear addresses of 48 bits.
    c.r[0] = 0x3030;
    break;
  default:
    break;
  }
  return c;
}

ISAKIT_CUT_Get_CPUID_Value {
  (void)s;
  struct cpuid c = cpuid((uint32_t)a0, (uint32_t)a1);
  typeof(isakit_cut_Get_CPUID_Value(s, a0, a1)) r = {};
  r.f0 = c.r[0];
  r.f1 = c.r[1];
  r.f2 = c.r[2];
  r.f3 = c.r[3];
  return r;
}
#endif

#define IO_READ(N)                                                             \
  ISAKIT_CUT_IO_Read_##N {                                                     \
    (void)s;                                                                   \
    (void)a1;                                                                  \
    fatal("read of I/O port 0x%x at RIP 0x%llx", (unsigned)a0,                 \
          (unsigned long long)guest_pc());                                     \
  }

#define IO_WRITE(N)                                                            \
  ISAKIT_CUT_IO_Write_##N {                                                    \
    (void)s;                                                                   \
    (void)a1;                                                                  \
    (void)a2;                                                                  \
    fatal("write of I/O port 0x%x at RIP 0x%llx", (unsigned)a0,                \
          (unsigned long long)guest_pc());                                     \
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

#ifdef ISAKIT_CUT_Iret_Pop_RIP_CS_Flags
ISAKIT_CUT_Iret_Pop_RIP_CS_Flags {
  (void)s;
  (void)a0;
  fatal("unsupported IRET at RIP 0x%llx", (unsigned long long)guest_pc());
}
#endif

#ifdef ISAKIT_CUT_Iret_Protected_Or_IA32e_Mode
ISAKIT_CUT_Iret_Protected_Or_IA32e_Mode {
  (void)s;
  (void)a0;
  (void)a1;
  (void)a2;
  (void)a3;
  (void)a4;
  fatal("unsupported IRET at RIP 0x%llx", (unsigned long long)guest_pc());
}
#endif

#ifdef ISAKIT_CUT_Handle_Virtual_8086_Mode_Interrupt_Redirection_Bitmap
ISAKIT_CUT_Handle_Virtual_8086_Mode_Interrupt_Redirection_Bitmap {
  (void)s;
  (void)a0;
  (void)a1;
  (void)a2;
  fatal("virtual-8086 mode at RIP 0x%llx", (unsigned long long)guest_pc());
}
#endif
