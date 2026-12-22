//===- cpu.c - x86-64 processor of the system-mode runtime ----------------===//
//
// Runs the instructions of an x86-64 processor, which starts a program in
// 64-bit mode at CPL 0, as the 64-bit boot protocol of Linux does: with the
// first 4 GiB of memory mapped to themselves and the address of the boot
// parameters in RSI. The model executes each instruction, delivers exceptions
// and interrupts, and translates addresses.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#include "../x86_64/decode.h"

#include <elf.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const struct machine machine = {
    .architecture = "x86-64",
    .elf_machine = EM_X86_64,
    .ram_base = 0,
    .timebase = TIMEBASE,
};

#define RFLAGS_IF (UINT64_C(1) << 9)

#define VECTOR_UNDEFINED 6
#define VECTOR_PROTECTION 13
#define VECTOR_PAGE_FAULT 14

struct isakit_state *cpu;
uint64_t now, tsc_offset;
bool halted;
struct event event;

// The address of the current instruction, which RIP does not hold while a root
// runs without the prefixes that have no effect.
static uint64_t current_rip;

static jmp_buf raise_target;

uint64_t machine_pc(void) { return current_rip; }

bool take_event(isakit_outcome outcome) {
  if (outcome == ISAKIT_OUTCOME_Retired)
    return false;
  if (outcome != ISAKIT_OUTCOME_Exception_X86__Event)
    fatal("outcome %s", isakit_outcome_names[outcome]);
  event.vector = (unsigned)cpu->payload.X86__Event.vector;
  event.error_code = (uint32_t)cpu->payload.X86__Event.error_code;
  event.address = (uint64_t)cpu->payload.X86__Event.linear_address;
  return true;
}

_Noreturn void raise_event(void) { longjmp(raise_target, 1); }

// Reports an event that the processor has delivered.
static void trace(const char *kind, unsigned vector) {
  fprintf(stderr, "isakit-system: %s %u", kind, vector);
  if (kind[0] == 'e')
    fprintf(stderr, ", error code 0x%x", event.error_code);
  if (kind[0] == 'e' && vector == VECTOR_PAGE_FAULT)
    fprintf(stderr, ", address 0x%llx", (unsigned long long)event.address);
  fprintf(stderr, ", from 0x%llx to 0x%llx at step %llu\n",
          (unsigned long long)current_rip, (unsigned long long)cpu->RIP,
          (unsigned long long)steps);
}

// The exception whose delivery has begun, if any. An access of the delivery may
// raise another one, which abandons it.
static bool is_delivering;
static unsigned delivered_vector;

// Delivers `event`, and the exceptions that its delivery raises.
static void deliver(struct isakit_state *s) {
  do {
    struct isakit_root_take_exception_args a = {
        .vector = event.vector,
        .linear_address = event.address,
        .error_code = event.error_code,
        .is_nested = is_delivering,
        .previous = is_delivering ? delivered_vector : 0};
    struct isakit_root_take_exception_result r;
    is_delivering = true;
    delivered_vector = event.vector;
    if (!take_event(isakit_root_take_exception(s, &a, &r)))
      is_delivering = false;
  } while (is_delivering);
  if (trace_traps)
    trace("exception", delivered_vector);
}

static void take_interrupt(struct isakit_state *s) {
  halted = false;
  current_rip = (uint64_t)s->RIP;
  unsigned vector = interrupt_acknowledge();
  struct isakit_root_take_interrupt_args a = {.vector = vector};
  struct isakit_root_take_interrupt_result r;
  if (take_event(isakit_root_take_interrupt(s, &a, &r)))
    raise_event();
  if (trace_traps)
    trace("interrupt", vector);
}

static _Noreturn void raise_exception(unsigned vector) {
  event = (struct event){.vector = vector};
  raise_event();
}

// Executes one instruction, or raises its exception.
static void step(struct isakit_state *s) {
  uint64_t rip = current_rip = (uint64_t)s->RIP;
  const uint8_t *bytes = fetch(s, rip);
  if (!bytes)
    raise_event();
  const struct decoded *instr = decode(bytes);
  if (!instr->root)
    raise_exception(instruction_length(bytes) > MAX_LENGTH ? VECTOR_PROTECTION
                                                           : VECTOR_UNDEFINED);
  // The iterations of a string instruction end when it has overwritten itself.
  static isakit_root_fn repeated;
  if (__builtin_expect(s->Repeat_String_Operation, 0) &&
      instr->root != repeated)
    s->Repeat_String_Operation = 0;
  unsigned skip = instr->skip;
  if (__builtin_expect(skip != 0, 0)) {
    // The model does not see the length of the prefixes that it runs without.
    if (instruction_length(bytes) > MAX_LENGTH)
      raise_exception(VECTOR_PROTECTION);
    s->RIP = rip + skip;
  }
  isakit_outcome outcome = instr->root(s, instr->canonical);
  if (__builtin_expect(outcome != ISAKIT_OUTCOME_Retired, 0)) {
    if (outcome != ISAKIT_OUTCOME_Exception_X86__Event)
      fatal("outcome %s of the instruction %02x %02x %02x %02x",
            isakit_outcome_names[outcome], bytes[0], bytes[1], bytes[2],
            bytes[3]);
    take_event(outcome);
    raise_event();
  }
  // The next iteration of a string instruction starts again at its prefixes.
  if (__builtin_expect(s->Repeat_String_Operation, 0)) {
    repeated = instr->root;
    s->RIP = rip;
  }
  tlb_check(s);
}

// Waits until the next event of a device, which may be the interrupt that ends
// a halt.
static void wait(struct isakit_state *s) {
  // Nothing wakes a processor that has disabled interrupts.
  if (!(s->RFLAGS & RFLAGS_IF))
    exit(0);
  uint64_t due = pit_advance();
  if (!interrupt_requested) {
    uint64_t ticks = due - now < TIMEBASE ? due - now : TIMEBASE;
    now += console_wait(ticks, now + ticks, 1);
    serial_poll();
  }
  next_event = now;
}

void machine_run(uint64_t limit) {
  struct isakit_state *s = cpu;
  // An exception ends its instruction, or the delivery of another event, here.
  if (setjmp(raise_target)) {
    s->RIP = current_rip;
    deliver(s);
    ++steps;
    ++now;
  }
  for (; steps < limit; ++steps, ++now) {
    if (__builtin_expect(now >= next_event, 0))
      devices_advance();
    // STI blocks interrupts for one instruction.
    bool is_blocked =
        s->Event_Blocked.STI_BLOCKING || s->Event_Blocked.MOVSS_BLOCKING;
    s->Event_Blocked.STI_BLOCKING = 0;
    if (__builtin_expect(interrupt_requested, 0) && !is_blocked &&
        (s->RFLAGS & RFLAGS_IF))
      take_interrupt(s);
    else if (__builtin_expect(halted, 0))
      wait(s);
    else
      step(s);
  }
}

// The structures that the processor starts with, in the first 64 KiB of the
// RAM: a global descriptor table, the boot parameters, a stack, and paging
// structures with pages of 2 MiB.
#define GDT 0x6000
#define BOOT_PARAMETERS 0x7000
#define STACK_TOP 0x9000
#define PML4 0x9000
#define PDPT 0xa000
#define DIRECTORIES 0xb000
#define MAPPED_GIB 4

#define CODE_SELECTOR 0x10
#define DATA_SELECTOR 0x18
#define CODE_DESCRIPTOR UINT64_C(0x00af9b000000ffff)
#define DATA_DESCRIPTOR UINT64_C(0x00cf93000000ffff)

#define ENTRY_TABLE UINT64_C(0x3)
#define ENTRY_LARGE UINT64_C(0x83)

static void write_ram(uint64_t address, uint64_t value, unsigned size) {
  memcpy(ram_pointer(address, size), &value, size);
}

// Writes the fields of the boot parameters that a kernel without a boot loader
// needs: the signature of the protocol, and a map of the memory, whose part
// from 640 KiB to 1 MiB is that of the firmware of a PC.
static void write_boot_parameters(void) {
  uint64_t size = 0;
  for (uint64_t step = UINT64_C(1) << 40; step >= PAGE_SIZE; step /= 2)
    if (ram_pointer(size + step - 1, 1))
      size += step;
  write_ram(BOOT_PARAMETERS + 0x1fe, 0xaa55, 2);
  write_ram(BOOT_PARAMETERS + 0x202, 0x53726448, 4);
  write_ram(BOOT_PARAMETERS + 0x206, 0x020c, 2);
  // A boot loader without an assigned number.
  write_ram(BOOT_PARAMETERS + 0x210, 0xff, 1);
  const uint64_t ranges[][2] = {{0, 0xa0000}, {0x100000, size - 0x100000}};
  write_ram(BOOT_PARAMETERS + 0x1e8, 2, 1);
  for (unsigned i = 0; i < 2; ++i) {
    uint64_t entry = BOOT_PARAMETERS + 0x2d0 + 20 * i;
    write_ram(entry, ranges[i][0], 8);
    write_ram(entry + 8, ranges[i][1], 8);
    write_ram(entry + 16, 1, 4);
  }
}

void machine_reset(const struct program *program) {
  static struct isakit_state state;
  struct isakit_state *s = cpu = &state;
  ram_claim("the boot data", GDT, DIRECTORIES + MAPPED_GIB * PAGE_SIZE - GDT);
  write_ram(GDT + CODE_SELECTOR, CODE_DESCRIPTOR, 8);
  write_ram(GDT + DATA_SELECTOR, DATA_DESCRIPTOR, 8);
  write_boot_parameters();
  write_ram(PML4, PDPT | ENTRY_TABLE, 8);
  for (uint64_t i = 0; i < MAPPED_GIB; ++i)
    write_ram(PDPT + 8 * i, (DIRECTORIES + PAGE_SIZE * i) | ENTRY_TABLE, 8);
  for (uint64_t i = 0; i < MAPPED_GIB * 512; ++i)
    write_ram(DIRECTORIES + 8 * i, i << 21 | ENTRY_LARGE, 8);

  s->RIP = current_rip = program->entry;
  s->GPR.e[6] = BOOT_PARAMETERS;
  s->GPR.e[4] = STACK_TOP;
  s->RFLAGS = 2;
  s->CR0 = 0x80000033;
  s->CR3 = PML4;
  s->CR4 = 0x620;
  s->IA32_EFER = 0x500;
  s->GDTR.base = GDT;
  s->GDTR.limit = 0x1f;
  s->CS.selector = CODE_SELECTOR;
  s->CS.descriptor = CODE_DESCRIPTOR;
#define DATA_SEGMENT(name)                                                     \
  s->name.selector = DATA_SELECTOR;                                            \
  s->name.descriptor = DATA_DESCRIPTOR;                                        \
  s->name.descriptor_valid = 1
  DATA_SEGMENT(SS);
#ifdef ISAKIT_STATE_DS_selector
  DATA_SEGMENT(DS);
#endif
#ifdef ISAKIT_STATE_ES_selector
  DATA_SEGMENT(ES);
#endif
  // The local descriptor table is null, and the task is a busy one.
  s->LDTR.descriptor = UINT64_C(0x0000820000000000);
  s->TR.descriptor = UINT64_C(0x00008b0000000000);
#ifdef ISAKIT_STATE_DR6
  s->DR6 = 0xffff0ff0;
#endif
#ifdef ISAKIT_STATE_IA32_MISC_ENABLE
  // Fast string operations.
  s->IA32_MISC_ENABLE = 1;
#endif
#ifdef ISAKIT_STATE_IA32_PAT
  s->IA32_PAT = UINT64_C(0x0007040600070406);
#endif
#ifdef ISAKIT_STATE_MXCSR
  s->MXCSR = 0x1f80;
#endif
#ifdef ISAKIT_STATE_FP87_Control
  s->FP87_Control = 0x37f;
#endif
#ifdef ISAKIT_STATE_FP87_Tag_Word
  s->FP87_Tag_Word = 0xffff;
#endif
}
