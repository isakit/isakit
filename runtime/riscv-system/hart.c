//===- hart.c - RISC-V hart of the system-mode runtime --------------------===//
//
// Runs the instructions of an RV64 or RV32 hart, which starts in machine mode
// with its ID in a0 and the address of the device tree in a1. The model
// executes each instruction, takes the traps of exceptions and interrupts, and
// translates addresses.
//
//===----------------------------------------------------------------------===//

#include "hart.h"

#include <stdio.h>
#include <string.h>

#ifndef EM_RISCV
#define EM_RISCV 243
#endif

const struct machine machine = {
    .architecture = ISAKIT_STATE_PC == 32 ? "RV32" : "RV64",
    .elf_machine = EM_RISCV,
    .ram_base = RAM_BASE,
    .timebase = TIMEBASE,
    .has_tohost = 1,
    .device_tree_register = "a1",
};

// The number of instructions in each tick of the timer.
#define STEPS_PER_TICK 100

// The longest wait of a WFI for the timer, in ticks.
#define WAIT_LIMIT TIMEBASE

// The number of ticks between looks at the input of a terminal.
#define TICKS_PER_POLL 1000

#define OPCODE_SYSTEM 0x73
#define MIE_MTIE (UINT64_C(1) << 7)

// A direct-mapped cache of the roots of instructions, so that an instruction
// is decoded once. An entry is keyed by the instruction, so a store to an
// instruction needs no flush.
static struct {
  uint32_t instr;
  isakit_root_fn root;
} decoded[1 << 16];

struct isakit_state *hart;
int interrupts_changed;

uint64_t machine_pc(void) { return (uint64_t)hart->PC; }

// Whether the counters of cycles and of retired instructions count at the
// privilege of the hart.
static int counts_cycle, counts_instret;

// Updates what the runtime derives from the CSRs and the privilege, after an
// instruction or a trap that may have changed them.
static void csrs_changed(struct isakit_state *s) {
  interrupts_changed = 1;
  tlb_check(s);
  struct isakit_root_counts_cycle_result cycle = {};
  struct isakit_root_counts_instret_result instret = {};
  if (isakit_root_counts_cycle(
          s, &(struct isakit_root_counts_cycle_args){.priv = s->cur_privilege},
          &cycle) != ISAKIT_OUTCOME_Retired ||
      isakit_root_counts_instret(
          s,
          &(struct isakit_root_counts_instret_args){.priv = s->cur_privilege},
          &instret) != ISAKIT_OUTCOME_Retired)
    fatal("the conditions of the counters failed");
  counts_cycle = (int)cycle.value;
  counts_instret = (int)instret.value;
}

// Reports a trap from the address `from`, which the hart has taken.
static void trace(struct isakit_state *s, const char *kind, uint64_t from) {
  int machine = s->cur_privilege == ISAKIT_Privilege_Machine;
  uint64_t cause = (uint64_t)(machine ? s->mcause.bits : s->scause.bits);
  // The highest bit tells an interrupt from an exception.
  cause &= ~(UINT64_C(1) << (ISAKIT_STATE_PC - 1));
  fprintf(stderr,
          "isakit-system: %s %llu, value 0x%llx, from 0x%llx to 0x%llx in %s "
          "mode at step %llu\n",
          kind, (unsigned long long)cause,
          (unsigned long long)(machine ? s->mtval : s->stval),
          (unsigned long long)from, (unsigned long long)s->PC,
          machine ? "machine" : "supervisor", (unsigned long long)steps);
}

// Takes the trap of the exception in last_trap.
static void take_exception(struct isakit_state *s) {
  uint64_t from = (uint64_t)s->PC;
  struct isakit_root_take_exception_args a = {.code = last_trap.cause,
                                              .value = last_trap.value};
  struct isakit_root_take_exception_result r = {};
  isakit_outcome outcome = isakit_root_take_exception(s, &a, &r);
  if (outcome != ISAKIT_OUTCOME_Retired)
    fatal("outcome %s of the trap of exception %u",
          isakit_outcome_names[outcome], last_trap.cause);
  if (trace_traps)
    trace(s, "exception", from);
  csrs_changed(s);
}

// Takes the next interrupt, if the hart takes one.
static void take_interrupt(struct isakit_state *s) {
  uint64_t from = (uint64_t)s->PC;
  isakit_outcome outcome = isakit_root_take_interrupt(s, 0);
  if (outcome == ISAKIT_OUTCOME_Cut_isakit_unretired) {
    interrupts_changed = 0;
    return;
  }
  if (outcome != ISAKIT_OUTCOME_Retired)
    fatal("outcome %s of an interrupt", isakit_outcome_names[outcome]);
  if (trace_traps)
    trace(s, "interrupt", from);
  csrs_changed(s);
}

// Ends the wait of a WFI. When no enabled interrupt is pending and the hart
// enables that of the timer, first advances the timer to it, within the limit
// of a wait.
static isakit_outcome end_wait(struct isakit_state *s, uint32_t instr) {
  if (!(s->mip.bits & s->mie.bits) && ((uint64_t)s->mie.bits & MIE_MTIE) &&
      s->mtime < s->mtimecmp) {
    uint64_t ticks = (uint64_t)(s->mtimecmp - s->mtime);
    if (ticks > WAIT_LIMIT)
      ticks = WAIT_LIMIT;
    s->mtime += console_wait(ticks, (uint64_t)s->mtime + ticks, 0);
  }
  struct isakit_root_end_wfi_args a = {.bits = instr};
  struct isakit_root_end_wfi_result r = {};
  return isakit_root_end_wfi(s, &a, &r);
}

// Fetches the instruction at the PC, a halfword or two that may be on
// different pages. Returns whether the fetch succeeded, and otherwise leaves
// its exception in last_trap.
static int fetch(struct isakit_state *s, uint32_t *instr) {
  uint64_t pc = (uint64_t)s->PC;
  const void *p = fetch_pointer(s, pc);
  if (!p)
    return 0;
  uint16_t low, high;
  memcpy(&low, p, 2);
  *instr = low;
  if ((low & 3) != 3)
    return 1;
  p = pc % PAGE_SIZE == PAGE_SIZE - 2 ? fetch_pointer(s, pc + 2)
                                      : (const uint8_t *)p + 2;
  if (!p)
    return 0;
  memcpy(&high, p, 2);
  *instr |= (uint32_t)high << 16;
  return 1;
}

// Executes one instruction, or takes the trap of its exception.
static void step(struct isakit_state *s) {
  uint32_t instr;
  if (!fetch(s, &instr)) {
    take_exception(s);
    return;
  }
  unsigned slot = (instr * UINT32_C(2654435761)) >> 16;
  if (!decoded[slot].root || decoded[slot].instr != instr) {
    decoded[slot].instr = instr;
    decoded[slot].root = isakit_decode(instr);
  }
#ifdef ISAKIT_STATE_minstret_increment
  s->minstret_increment = counts_instret;
#endif
  isakit_outcome outcome = ISAKIT_OUTCOME_Undecoded;
  if (decoded[slot].root)
    outcome = decoded[slot].root(s, instr);
#ifdef ISAKIT_OUTCOME_Cut_isakit_wait
  if (outcome == ISAKIT_OUTCOME_Cut_isakit_wait)
    outcome = end_wait(s, instr);
#endif
  switch (outcome) {
  case ISAKIT_OUTCOME_Retired:
#if defined(ISAKIT_STATE_minstret) && defined(ISAKIT_STATE_minstret_increment)
    if (s->minstret_increment)
      ++s->minstret;
#endif
    if ((instr & 0x7f) == OPCODE_SYSTEM)
      csrs_changed(s);
    return;
  case ISAKIT_OUTCOME_Cut_isakit_trap:
    take_exception(s);
    return;
  case ISAKIT_OUTCOME_Undecoded:
    last_trap.cause = CAUSE_ILLEGAL_INSTRUCTION;
    last_trap.value = instr;
    take_exception(s);
    return;
  default:
    fatal("outcome %s of the instruction 0x%08x", isakit_outcome_names[outcome],
          instr);
  }
}

void machine_reset(const struct program *program) {
  static struct isakit_state state;
  hart = &state;
  htif_init(program->tohost);
  state.pc_reset_address = program->entry;
  state.x11 = program->device_tree;
  isakit_outcome outcome = isakit_root_hart_reset(&state, 0);
  if (outcome != ISAKIT_OUTCOME_Retired)
    fatal("outcome %s of the reset", isakit_outcome_names[outcome]);
  csrs_changed(&state);
}

void machine_run(uint64_t limit) {
  struct isakit_state *s = hart;
  unsigned until_poll = TICKS_PER_POLL;
  for (unsigned until_tick = STEPS_PER_TICK; steps < limit; ++steps) {
    while (interrupts_changed)
      take_interrupt(s);
    step(s);
#ifdef ISAKIT_STATE_mcycle
    if (counts_cycle)
      ++s->mcycle;
#endif
    if (--until_tick == 0) {
      until_tick = STEPS_PER_TICK;
      ++s->mtime;
      interrupts_changed = 1;
      if (--until_poll == 0) {
        until_poll = TICKS_PER_POLL;
        if (console_is_terminal())
          console_poll();
      }
    }
  }
}
