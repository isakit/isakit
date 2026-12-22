// Runs the program of x86-system.test on a model with the roots of
// spec/x86_64/system-roots.yaml. The memory holds the segments of the program,
// each access walks the page tables, and the devices are the serial port, the
// part of the timer and the interrupt controller that the program uses, and
// the debug exit of QEMU. A fault of an access leaves the root, so that the
// harness also reports an instruction that changes the state before it faults.
#include "model.h"
#include <setjmp.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MEMORY_SIZE (UINT64_C(64) << 20)
// The address that the linker script gives the page tables.
#define PAGE_TABLES 0x100000

enum kind { LOAD, STORE, FETCH };

struct event {
  unsigned vector;
  uint32_t error_code;
  uint64_t address;
};

static struct isakit_state state, before;
static uint8_t *memory;
static jmp_buf fault;
static struct event event;
static uint64_t steps;
static bool timer_pending, port_accessed;

static void fail(const char *message) {
  fflush(stdout);
  fprintf(stderr, "%s at RIP 0x%llx after %llu steps\n", message,
          (unsigned long long)before.RIP, (unsigned long long)steps);
  exit(1);
}

// Takes the event of an outcome, or returns false for a root that retired.
static bool take_event(isakit_outcome outcome) {
  if (outcome == ISAKIT_OUTCOME_Retired)
    return false;
  if (outcome != ISAKIT_OUTCOME_Exception_X86__Event)
    fail(isakit_outcome_names[outcome]);
  event.vector = (unsigned)state.payload.X86__Event.vector;
  event.error_code = state.payload.X86__Event.error_code;
  event.address = state.payload.X86__Event.linear_address;
  return true;
}

// Translates an address, or returns false with the event of the fault.
static bool translate(uint64_t address, bool is_user, bool is_implicit,
                      enum kind kind, uint64_t *physical) {
  isakit_outcome outcome;
  if (kind == LOAD) {
    struct isakit_root_translate_load_args args = {
        .address = address, .is_user = is_user, .is_implicit = is_implicit};
    struct isakit_root_translate_load_result result;
    outcome = isakit_root_translate_load(&state, &args, &result);
    *physical = result.value;
  } else if (kind == STORE) {
    struct isakit_root_translate_store_args args = {
        .address = address, .is_user = is_user, .is_implicit = is_implicit};
    struct isakit_root_translate_store_result result;
    outcome = isakit_root_translate_store(&state, &args, &result);
    *physical = result.value;
  } else {
    struct isakit_root_translate_fetch_args args = {.address = address,
                                                    .is_user = is_user};
    struct isakit_root_translate_fetch_result result;
    outcome = isakit_root_translate_fetch(&state, &args, &result);
    *physical = result.value;
  }
  return !take_event(outcome);
}

static uint8_t *physical_memory(uint64_t address, unsigned size) {
  if (address > MEMORY_SIZE - size)
    fail("access outside the memory");
  return memory + address;
}

// Accesses the bytes at an address once all of them translate.
static void access_memory(uint64_t address, unsigned size, bool is_user,
                          bool is_implicit, enum kind kind, bool is_write,
                          void *data) {
  uint64_t physical[2];
  unsigned first = 4096 - address % 4096;
  if (first > size)
    first = size;
  if (!translate(address, is_user, is_implicit, kind, &physical[0]) ||
      (first < size &&
       !translate(address + first, is_user, is_implicit, kind, &physical[1])))
    longjmp(fault, 1);
  for (unsigned i = 0; i < size; ++i) {
    uint8_t *byte = physical_memory(
        i < first ? physical[0] + i : physical[1] + i - first, 1);
    if (is_write)
      *byte = ((uint8_t *)data)[i];
    else
      ((uint8_t *)data)[i] = *byte;
  }
}

#define READ_LINEAR(N)                                                         \
  ISAKIT_CUT_X86__Read_Linear_##N {                                            \
    isakit_b##N value = 0;                                                     \
    access_memory(a0, N / 8, a2, a3, a4 ? STORE : LOAD, false, &value);        \
    return value;                                                              \
  }
#define WRITE_LINEAR(N)                                                        \
  ISAKIT_CUT_X86__Write_Linear_##N {                                           \
    access_memory(a0, N / 8, a2, a3, STORE, true, &a4);                        \
  }
READ_LINEAR(8)
READ_LINEAR(16)
READ_LINEAR(32)
READ_LINEAR(64)
WRITE_LINEAR(8)
WRITE_LINEAR(16)
WRITE_LINEAR(32)
WRITE_LINEAR(64)

ISAKIT_CUT_X86__Check_Linear {
  uint64_t physical;
  uint64_t last = a0 + a1 / 8 - 1;
  enum kind kind = a4 ? STORE : LOAD;
  if (!translate(a0, a2, a3, kind, &physical) ||
      (last / 4096 != a0 / 4096 &&
       !translate(last & ~UINT64_C(4095), a2, a3, kind, &physical)))
    longjmp(fault, 1);
}

ISAKIT_CUT_X86__Read_Physical_64 {
  uint64_t value;
  memcpy(&value, physical_memory(a0, 8), 8);
  return value;
}
ISAKIT_CUT_X86__Write_Physical_8 { *physical_memory(a0, 1) = a2; }

ISAKIT_CUT_TLB__Invalidate_All_Entries {}
ISAKIT_CUT_TLB__Invalidate_By_PCID {}
ISAKIT_CUT_TLB__Invalidate_By_PCID_And_Address {}
ISAKIT_CUT_X86__Write_Time_Stamp_Counter {}
ISAKIT_CUT_Read_Time_Stamp_Counter { return steps; }
ISAKIT_CUT_Triple_Fault_Shutdown { fail("triple fault"); }
ISAKIT_CUT_Instr_HLT { fail("halt"); }
ISAKIT_CUT_Emulate_FSUB_For_Compare {
  fail("comparison");
  return 0;
}

// The transmitter of the serial port is always empty.
ISAKIT_CUT_IO_Read_8 {
  port_accessed = true;
  return a0 == 0x3fd ? 0x60 : a0 == 0x20 ? timer_pending : 0;
}
ISAKIT_CUT_IO_Read_16 { return 0; }
ISAKIT_CUT_IO_Read_32 { return 0; }
ISAKIT_CUT_IO_Write_8 {
  if (a0 == 0x3f8)
    putchar((int)a2);
  else if (a0 == 0x43)
    timer_pending = true;
  else if (a0 == 0xf4)
    exit(0);
}

// Reports a change of the state before a fault. The next address, the
// instruction window, and the flag of a taken branch are not state of the
// processor, and STI blocks interrupts before it checks the privilege.
static void check_unchanged(void) {
  struct isakit_state after = state;
#define IGNORE(field) memcpy(&after.field, &before.field, sizeof after.field)
  IGNORE(payload);
  IGNORE(Next_IP);
  IGNORE(X86__Window);
  IGNORE(Branch_Taken);
  IGNORE(Event_Blocked.STI_BLOCKING);
  if (port_accessed || memcmp(&after, &before, sizeof after))
    fail("the state changed before a fault");
}

// Delivers an exception, whose delivery may raise another one.
static void deliver(void) {
  struct isakit_root_take_exception_args args = {
      .vector = event.vector,
      .linear_address = event.address,
      .error_code = event.error_code};
  struct isakit_root_take_exception_result result;
  for (;;) {
    before = state;
    if (!setjmp(fault) &&
        !take_event(isakit_root_take_exception(&state, &args, &result)))
      return;
    before.CR2 = state.CR2;
    check_unchanged();
    args.is_nested = 1;
    args.previous = args.vector;
    args.vector = event.vector;
    args.linear_address = event.address;
    args.error_code = event.error_code;
  }
}

static void take_interrupt(unsigned vector) {
  struct isakit_root_take_interrupt_args args = {.vector = vector};
  struct isakit_root_take_interrupt_result result;
  before = state;
  if (setjmp(fault) ||
      take_event(isakit_root_take_interrupt(&state, &args, &result)))
    deliver();
}

static void step(void) {
  bool is_blocked =
      state.Event_Blocked.STI_BLOCKING || state.Event_Blocked.MOVSS_BLOCKING;
  state.Event_Blocked.STI_BLOCKING = 0;
  if (timer_pending && (state.RFLAGS & 0x200) && !is_blocked) {
    timer_pending = false;
    take_interrupt(0x20);
    return;
  }

  before = state;
  uint64_t rip = state.RIP;
  bool is_user = state.CPL == 3;
  isakit_b120 window = 0;
  unsigned i = 0;
  while (i < 15) {
    uint64_t physical;
    if (!translate(rip + i, is_user, false, FETCH, &physical)) {
      if (i)
        break;
      deliver();
      return;
    }
    do
      window |= (isakit_b120)*physical_memory(physical++, 1) << (8 * i);
    while (++i < 15 && (rip + i) % 4096);
  }
  isakit_root_fn root = isakit_decode(window);
  if (!root)
    fail("no encoding");
  port_accessed = false;
  state.Next_IP = rip;
  bool is_event = setjmp(fault) || take_event(root(&state, window));
  if (i < 15 && state.Next_IP - rip > i)
    fail("an instruction continues on a page that is not present");
  if (is_event) {
    check_unchanged();
    deliver();
  }
}

static uint64_t field(const uint8_t *file, uint64_t offset, unsigned size) {
  uint64_t value = 0;
  for (unsigned i = 0; i < size; ++i)
    value |= (uint64_t)file[offset + i] << (8 * i);
  return value;
}

// Loads the ELF file of the program and starts it in 64-bit mode with the page
// tables of the program.
int main(int argc, char **argv) {
  static uint8_t file[1 << 20];
  FILE *input = argc == 2 ? fopen(argv[1], "rb") : NULL;
  if (!input || !fread(file, 1, sizeof file, input))
    return 2;
  memory = calloc(MEMORY_SIZE, 1);
  uint64_t headers = field(file, 32, 8);
  for (uint64_t i = 0; i < field(file, 56, 2); ++i) {
    uint64_t header = headers + 56 * i;
    if (field(file, header, 4) == 1)
      memcpy(physical_memory(field(file, header + 24, 8),
                             (unsigned)field(file, header + 32, 8)),
             file + field(file, header + 8, 8), field(file, header + 32, 8));
  }
  state.RIP = field(file, 24, 8);
  state.CR0 = 0x80000033;
  state.CR3 = PAGE_TABLES;
  state.CR4 = 0x620;
  state.IA32_EFER = 0x500;
  state.RFLAGS = 2;
  state.DR6 = 0xffff0ff0;
  state.IA32_PAT = UINT64_C(0x0007040600070406);
  state.CS.selector = 8;
  state.CS.descriptor = UINT64_C(0x00af9b000000ffff);
  for (; steps < 5000000; ++steps)
    step();
  fail("the limit of steps was reached");
}
