//===- cpu.c - AArch64 processor of the system-mode runtime ---------------===//
//
// Runs the instructions of an A64 processor, which starts at EL1 with the
// address of the device tree in x0, as the boot protocol of Linux asks. The
// model executes each instruction, takes exceptions and interrupts, and
// translates addresses. The runtime initializes the registers, advances the
// timer, and serves the PSCI calls that HVC and SMC make.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#include <elf.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>

const struct machine machine = {
    .architecture = "AArch64",
    .elf_machine = EM_AARCH64,
    .ram_base = RAM_BASE,
    .timebase = TIMEBASE,
    .image_magic = UINT32_C(0x644d5241),
    .device_tree_register = "x0",
};

// The number of instructions in each tick of the timer.
#define STEPS_PER_TICK 100

// The longest wait of a WFI, in ticks.
#define WAIT_LIMIT TIMEBASE

// The number of ticks between looks at the input.
#define TICKS_PER_POLL 1000

// The bits of MDSCR_EL1 that enable software step, and the breakpoints and
// watchpoints.
#define MDSCR_SS 1
#define MDSCR_MDE 0x8000

#define INSTR_HVC_0 UINT32_C(0xd4000002)
#define INSTR_SMC_0 UINT32_C(0xd4000003)
#define INSTR_ERET UINT32_C(0xd69f03e0)
#define INSTR_WFI UINT32_C(0xd503207f)

// The bits of CNTV_CTL_EL0 and CNTP_CTL_EL0.
#define TIMER_ENABLE 1
#define TIMER_IMASK 2
#define TIMER_ISTATUS 4

// A direct-mapped cache of the roots of instructions, so that an instruction
// is decoded once. An entry is keyed by the instruction, so a store to an
// instruction needs no flush.
static struct {
  uint32_t instr;
  isakit_root_fn root;
} decoded[1 << 16];

struct isakit_state *cpu;
uint32_t current_instruction;
struct isakit_root_take_exception_args exception;
int interrupts_changed, branch_taken, wait_requested;
static int timers_changed;
static jmp_buf raise_target;

uint64_t machine_pc(void) { return (uint64_t)cpu->PC; }

_Noreturn void raise_exception(void) { longjmp(raise_target, 1); }

// The registers that identify the processor and its features, those that the
// configuration of the model implements.
static void identify(struct isakit_state *s) {
#ifdef ISAKIT_STATE_MIDR_EL1
  // The implementer 0 is reserved for software.
  s->MIDR_EL1 = 0x000f0000;
#endif
#ifdef ISAKIT_STATE_MPIDR_EL1
  s->MPIDR_EL1 = 0x80000000;
#endif
#ifdef ISAKIT_STATE_CTR_EL0
  // Cache lines of 64 bytes, and no maintenance for the coherence of
  // instructions and data.
  s->CTR_EL0 = 0xb444c004;
#endif
#ifdef ISAKIT_STATE_CNTFRQ_EL0
  s->CNTFRQ_EL0 = TIMEBASE;
#endif
#ifdef ISAKIT_STATE_ID_AA64PFR0_EL1
  // EL0 and EL1 in AArch64, floating point, Advanced SIMD, and the System
  // registers of the GIC, without the speculation that CSV2 and CSV3 exclude.
  s->ID_AA64PFR0_EL1 = 0x1100000001000011;
#endif
#ifdef ISAKIT_STATE_ID_AA64DFR0_EL1
  // The Armv8 debug architecture with six breakpoints, two of them aware of
  // the context, and four watchpoints.
  s->ID_AA64DFR0_EL1 = 0x10305006;
#endif
#ifdef ISAKIT_STATE_ID_AA64ISAR0_EL1
  // RNDR, FlagM2, DotProd, SM4, SM3, SHA3, RDM, LSE, CRC32, SHA512, SHA256,
  // SHA1, AES, and PMULL.
  s->ID_AA64ISAR0_EL1 = 0x1020111110212120;
#endif
#ifdef ISAKIT_STATE_ID_AA64ISAR1_EL1
  // I8MM, SB, FRINTTS, LRCPC2, JSCVT, and DPB2.
  s->ID_AA64ISAR1_EL1 = 0x0010001100201002;
#endif
#ifdef ISAKIT_STATE_ID_AA64MMFR0_EL1
  // The 4 KB granule alone, ASIDs of 16 bits, and physical addresses of 48
  // bits.
  s->ID_AA64MMFR0_EL1 = 0x0f000025;
#endif
}

void machine_reset(const struct program *program) {
  static struct isakit_state state;
  struct isakit_state *s = cpu = &state;
  identify(s);
  s->PC = program->entry;
#ifdef ISAKIT_STATE_R
  s->R.e[0] = program->device_tree;
#endif
  s->PSTATE.EL = 1;
#ifdef ISAKIT_STATE_PSTATE_SP
  s->PSTATE.SP = 1;
#endif
  s->PSTATE.D = s->PSTATE.A = s->PSTATE.I = s->PSTATE.F = 1;
  // The bits that are RES1, with the MMU and the caches off.
  s->SCTLR_EL1 = 0x30d00800;
  // A value that spec/aarch64/system.yaml allows, which has no effect while
  // the MMU is off.
  s->TCR_EL1 = 0x5b5103510;
#ifdef ISAKIT_STATE_ICC_SRE_EL1
  s->ICC_SRE_EL1 = 7;
#endif
#ifdef ISAKIT_STATE_ICC_CTLR_EL1
  // Five bits of priority and INTIDs of 16 bits.
  s->ICC_CTLR_EL1 = 0x400;
#endif
  gic_init();
  interrupts_changed = 1;
}

// Reports an exception from the address `from`, which the processor has taken.
static void trace(struct isakit_state *s, uint64_t from) {
  static const char *const vectors[] = {"exception", "IRQ", "FIQ", "SError"};
  fprintf(stderr,
          "isakit-system: %s, ESR 0x%llx, FAR 0x%llx, from 0x%llx to 0x%llx at "
          "step %llu\n",
          vectors[(unsigned)exception.vect_offset_in / 0x80 % 4],
          (unsigned long long)s->ESR_EL1, (unsigned long long)s->FAR_EL1,
          (unsigned long long)from, (unsigned long long)s->PC,
          (unsigned long long)steps);
}

// Takes the exception in `exception`.
static void take_exception(struct isakit_state *s) {
  uint64_t from = (uint64_t)s->PC;
  struct isakit_root_take_exception_result r = {};
  isakit_outcome outcome = isakit_root_take_exception(s, &exception, &r);
  if (outcome != ISAKIT_OUTCOME_Exception_EndOfInstructionException)
    fatal("outcome %s of an exception", isakit_outcome_names[outcome]);
  if (trace_traps)
    trace(s, from);
  interrupts_changed = 1;
}

// Runs a root that ends with an exception, and takes it.
static void take(struct isakit_state *s, isakit_root_fn root) {
  isakit_outcome outcome = root(s, current_instruction);
  if (outcome != ISAKIT_OUTCOME_Cut_AArch64_TakeException)
    fatal("outcome %s of an exception", isakit_outcome_names[outcome]);
  take_exception(s);
}

static uint64_t counter(const struct isakit_state *s) {
  return (uint64_t)(s->PhysicalCount >> 24);
}

static void advance_timer(struct isakit_state *s, uint64_t ticks) {
  s->PhysicalCount += (isakit_b88)ticks << 24;
  timers_changed = 1;
}

static int timer_fires(uint64_t control) {
  return (control & (TIMER_ENABLE | TIMER_IMASK | TIMER_ISTATUS)) ==
         (TIMER_ENABLE | TIMER_ISTATUS);
}

// Updates the interrupts of the timers.
static void update_timers(struct isakit_state *s) {
  timers_changed = 0;
  isakit_outcome outcome = isakit_root_check_timers(s, 0);
  if (outcome != ISAKIT_OUTCOME_Retired)
    fatal("outcome %s of the timers", isakit_outcome_names[outcome]);
  gic_set_line(INTID_VIRTUAL_TIMER, timer_fires((uint64_t)s->CNTV_CTL_EL0));
  gic_set_line(INTID_PHYSICAL_TIMER, timer_fires((uint64_t)s->CNTP_CTL_EL0));
}

// Takes the next interrupt, if PSTATE does not mask it. Returns whether the
// processor took one.
static int take_interrupt(struct isakit_state *s) {
  interrupts_changed = 0;
  enum signal signal = gic_signal();
#ifdef ISAKIT_STATE_ISR_EL1
  s->ISR_EL1 = (signal == SIGNAL_IRQ) << 7 | (signal == SIGNAL_FIQ) << 6;
#endif
  if (signal == SIGNAL_IRQ && !s->PSTATE.I)
    take(s, isakit_root_take_irq);
  else if (signal == SIGNAL_FIQ && !s->PSTATE.F)
    take(s, isakit_root_take_fiq);
  else
    return 0;
  return 1;
}

// Returns the ticks until an enabled timer fires, within the limit of a wait.
static uint64_t ticks_until(uint64_t control, uint64_t compare, uint64_t now) {
  if ((control & (TIMER_ENABLE | TIMER_IMASK)) != TIMER_ENABLE)
    return WAIT_LIMIT;
  if (compare <= now)
    return 0;
  return compare - now < WAIT_LIMIT ? compare - now : WAIT_LIMIT;
}

// Waits for an interrupt, which ends the wait even when PSTATE masks it, by
// advancing the timer to the next one.
static void wait_for_interrupt(struct isakit_state *s) {
  uart_poll();
  update_timers(s);
  if (gic_signal() != SIGNAL_NONE)
    return;
  uint64_t now = counter(s);
  uint64_t virtual = ticks_until((uint64_t)s->CNTV_CTL_EL0,
                                 (uint64_t)s->CNTV_CVAL_EL0, now);
  uint64_t physical =
      ticks_until((uint64_t)s->CNTP_CTL_EL0, (uint64_t)s->CNTP_CVAL_EL0, now);
  uint64_t ticks = virtual < physical ? virtual : physical;
  advance_timer(s, console_wait(ticks, now + ticks, 1));
  uart_poll();
}

// The functions of PSCI and their results.
#define PSCI_VERSION 0x84000000
#define PSCI_MIGRATE_INFO_TYPE 0x84000006
#define PSCI_SYSTEM_OFF 0x84000008
#define PSCI_SYSTEM_RESET 0x84000009
#define PSCI_FEATURES 0x8400000a
#define PSCI_NOT_SUPPORTED UINT64_C(0xffffffffffffffff)

static int psci_implements(uint32_t function) {
  switch (function) {
  case PSCI_VERSION:
  case PSCI_MIGRATE_INFO_TYPE:
  case PSCI_SYSTEM_OFF:
  case PSCI_SYSTEM_RESET:
  case PSCI_FEATURES:
    return 1;
  default:
    return 0;
  }
}

// Serves the call of firmware in x0 to x3.
static void call_firmware(struct isakit_state *s) {
  uint32_t function = (uint32_t)s->R.e[0];
  switch (function) {
  case PSCI_VERSION:
    s->R.e[0] = 0x10001;
    break;
  case PSCI_MIGRATE_INFO_TYPE:
    // There is no trusted operating system to migrate.
    s->R.e[0] = 2;
    break;
  case PSCI_SYSTEM_OFF:
    exit(0);
  case PSCI_SYSTEM_RESET:
    fatal("the program reset the machine");
  case PSCI_FEATURES:
    s->R.e[0] = psci_implements((uint32_t)s->R.e[1]) ? 0 : PSCI_NOT_SUPPORTED;
    break;
  default:
    s->R.e[0] = PSCI_NOT_SUPPORTED;
  }
}

// Whether the current instruction is a call to firmware. The model has no
// Exception level that serves one, so the instruction is UNDEFINED in it.
static int calls_firmware(struct isakit_state *s) {
  return s->PSTATE.EL == 1 && (current_instruction == INSTR_HVC_0 ||
                               current_instruction == INSTR_SMC_0);
}

// Whether an instruction may write a System register or complete the write of
// one: MSR, SYS, and the barriers and hints that share their encoding space.
static int writes_system(uint32_t instr) {
  return (instr & UINT32_C(0xffe00000)) == UINT32_C(0xd5000000);
}

// Reports once that breakpoints and watchpoints have no effect.
static void check_debug(struct isakit_state *s) {
  static int reported;
  if (reported || !(s->MDSCR_EL1 & MDSCR_MDE))
    return;
  reported = 1;
  fprintf(stderr, "isakit-system: the program enables breakpoints or "
                  "watchpoints, which never match\n");
}

// Runs a root of software step. Returns whether it took an exception.
static int run_step_root(struct isakit_state *s, isakit_root_fn root) {
  isakit_outcome outcome = root(s, 0);
  if (outcome == ISAKIT_OUTCOME_Retired)
    return 0;
  if (outcome != ISAKIT_OUTCOME_Cut_AArch64_TakeException)
    fatal("outcome %s of software step", isakit_outcome_names[outcome]);
  take_exception(s);
  return 1;
}

// Follows an instruction that ended without an exception.
static void retire(struct isakit_state *s) {
  if (!branch_taken)
    s->PC += 4;
  if (s->MDSCR_EL1 & MDSCR_SS)
    run_step_root(s, isakit_root_advance_software_step);
  if (writes_system(current_instruction)) {
    check_debug(s);
    tlb_check(s);
    interrupts_changed = timers_changed = 1;
    if (wait_requested) {
      wait_requested = 0;
      if (current_instruction == INSTR_WFI)
        wait_for_interrupt(s);
    }
  } else if (current_instruction == INSTR_ERET) {
    interrupts_changed = 1;
  }
}

// Executes one instruction, or takes its exception.
static void step(struct isakit_state *s) {
  if (s->MDSCR_EL1 & MDSCR_SS &&
      run_step_root(s, isakit_root_check_software_step))
    return;
  uint32_t instr = current_instruction = fetch(s, (uint64_t)s->PC);
#ifdef ISAKIT_STATE_PSTATE_IL
  if (s->PSTATE.IL) {
    take(s, isakit_root_check_illegal_state);
    return;
  }
#endif
  unsigned slot = (instr * UINT32_C(2654435761)) >> 16;
  if (!decoded[slot].root || decoded[slot].instr != instr) {
    decoded[slot].instr = instr;
    decoded[slot].root = isakit_decode(instr);
  }
  branch_taken = 0;
  isakit_outcome outcome = ISAKIT_OUTCOME_Undecoded;
  if (decoded[slot].root)
    outcome = decoded[slot].root(s, instr);
  switch (outcome) {
  case ISAKIT_OUTCOME_Retired:
    retire(s);
    return;
  case ISAKIT_OUTCOME_Exception_EndOfInstructionException:
    if (s->payload.EndOfInstructionException.reason !=
        ISAKIT_EndOfInstructionReason_Retired)
      break;
    retire(s);
    return;
  case ISAKIT_OUTCOME_Cut_AArch64_TakeException:
    if (calls_firmware(s)) {
      call_firmware(s);
      s->PC += 4;
    } else {
      take_exception(s);
    }
    return;
  case ISAKIT_OUTCOME_Undecoded:
    if (calls_firmware(s)) {
      call_firmware(s);
      s->PC += 4;
    } else {
      take(s, isakit_root_undefined);
    }
    return;
  }
  fatal("outcome %s of the instruction 0x%08x", isakit_outcome_names[outcome],
        instr);
}

// Counts a step, and advances the timer and looks at the input when it is time.
static void count_step(struct isakit_state *s) {
  static unsigned until_tick = STEPS_PER_TICK, until_poll = TICKS_PER_POLL;
  ++steps;
  if (--until_tick)
    return;
  until_tick = STEPS_PER_TICK;
  advance_timer(s, 1);
  interrupts_changed = 1;
  if (--until_poll)
    return;
  until_poll = TICKS_PER_POLL;
  uart_poll();
}

void machine_run(uint64_t limit) {
  struct isakit_state *s = cpu;
  // An access that raises an exception ends its instruction here.
  if (setjmp(raise_target)) {
    take_exception(s);
    count_step(s);
  }
  while (steps < limit) {
    if (interrupts_changed) {
      if (timers_changed)
        update_timers(s);
      if (!take_interrupt(s))
        step(s);
    } else {
      step(s);
    }
    count_step(s);
  }
}
