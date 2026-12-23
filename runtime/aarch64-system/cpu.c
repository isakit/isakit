//===- cpu.c - AArch64 processor of the system-mode runtime ---------------===//
//
// Runs the instructions of an A64 processor, which starts at its highest
// Exception level, from EL1 to EL3, with the address of the device tree in x0,
// as the boot protocol of Linux asks. The model executes each instruction,
// takes exceptions and interrupts, and translates addresses. The runtime
// initializes the registers, advances the timer, and without EL3 serves the
// PSCI calls that HVC and SMC make.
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
#ifdef HAVE_EL3
    .memories = (const struct memory[]){{SECURE_FLASH_BASE, SECURE_FLASH_SIZE},
                                        {SECURE_RAM_BASE, SECURE_RAM_SIZE},
                                        {0}},
#endif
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
unsigned exception_level;
int interrupts_changed, branch_taken, wait_requested;
static int timers_changed;
static jmp_buf raise_target;

uint64_t machine_pc(void) { return (uint64_t)cpu->PC; }

_Noreturn void raise_exception(void) { longjmp(raise_target, 1); }

// The registers that identify the processor and its features, those that the
// configuration of the model implements.
static void identify(struct isakit_state *s) {
#ifdef ISAKIT_STATE_MIDR_EL1
  // The implementer 0 is reserved for software. The part is that of the generic
  // processor of QEMU, which firmware for the virt machine supports.
  s->MIDR_EL1 = 0x000f0510;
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
#ifdef HAVE_EL2
  s->ID_AA64PFR0_EL1 |= 0x100;
#endif
#ifdef HAVE_EL3
  s->ID_AA64PFR0_EL1 |= 0x1000;
#endif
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
#ifdef ISAKIT_STATE_VPIDR_EL2
  // The value that EL1 reads until a hypervisor chooses another.
  s->VPIDR_EL2 = s->MIDR_EL1;
#endif
#ifdef ISAKIT_STATE_VMPIDR_EL2
  s->VMPIDR_EL2 = s->MPIDR_EL1;
#endif
#ifdef ISAKIT_STATE_ICH_VTR_EL2
  // Four list registers, with five bits of priority and of preemption, INTIDs
  // of 16 bits, and no direct injection of virtual interrupts.
  s->ICH_VTR_EL2 = 0x90180003;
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
#ifdef HAVE_EL2
  s->PSTATE.EL = 2;
  s->SCTLR_EL2 = 0x30c50830;
  s->TCR_EL2 = 0x80853510;
  s->VTCR_EL2 = 0x80053510;
#ifdef ISAKIT_STATE_ICC_SRE_EL2
  s->ICC_SRE_EL2 = 0xf;
#endif
#else
  s->PSTATE.EL = 1;
#endif
#ifdef HAVE_EL3
  s->PSTATE.EL = 3;
  s->SCTLR_EL3 = 0x30c50830;
  s->TCR_EL3 = 0x80800000;
  // AArch64 below EL3, in the Secure state.
  s->SCR_EL3 = 0x430;
#ifdef ISAKIT_STATE_ICC_SRE_EL3
  s->ICC_SRE_EL3 = 0xf;
#endif
#endif
#ifdef ISAKIT_STATE_PSTATE_SP
  s->PSTATE.SP = 1;
#endif
  s->PSTATE.D = s->PSTATE.A = s->PSTATE.I = s->PSTATE.F = 1;
  // The bits that are RES1, with the MMU and the caches off.
  s->SCTLR_EL1 = 0x30d00800;
  // The translation controls have values that the configuration allows, which
  // have no effect while the MMU is off.
  s->TCR_EL1 = 0x5b5103510;
#ifdef ISAKIT_STATE_ICC_SRE_EL1
  s->ICC_SRE_EL1 = 7;
#endif
#ifdef ISAKIT_STATE_ICC_SRE_EL1_S
  s->ICC_SRE_EL1_S = s->ICC_SRE_EL1_NS = 7;
#endif
  // Five bits of priority and INTIDs of 16 bits.
#ifdef ISAKIT_STATE_ICC_CTLR_EL1
  s->ICC_CTLR_EL1 = 0x400;
#endif
#ifdef ISAKIT_STATE_ICC_CTLR_EL1_S
  s->ICC_CTLR_EL1_S = s->ICC_CTLR_EL1_NS = 0x400;
#endif
#ifdef ISAKIT_STATE_ICC_CTLR_EL3
  s->ICC_CTLR_EL3 = 0x400;
#endif
  gic_init();
  interrupts_changed = 1;
}

// Reports an exception from the address `from`, which the processor has taken.
static void trace(struct isakit_state *s, uint64_t from) {
  static const char *const vectors[] = {"exception", "IRQ", "FIQ", "SError"};
  uint64_t syndrome = (uint64_t)s->ESR_EL1, address = (uint64_t)s->FAR_EL1;
#ifdef HAVE_EL2
  if (exception_level == 2) {
    syndrome = (uint64_t)s->ESR_EL2;
    address = (uint64_t)s->FAR_EL2;
  }
#endif
#ifdef HAVE_EL3
  if (exception_level == 3) {
    syndrome = (uint64_t)s->ESR_EL3;
    address = (uint64_t)s->FAR_EL3;
  }
#endif
  fprintf(stderr,
          "isakit-system: %s to EL%u, ESR 0x%llx, FAR 0x%llx, from 0x%llx to "
          "0x%llx at step %llu\n",
          vectors[(unsigned)exception.vect_offset_in / 0x80 % 4],
          exception_level, (unsigned long long)syndrome,
          (unsigned long long)address, (unsigned long long)from,
          (unsigned long long)s->PC, (unsigned long long)steps);
}

// Runs the root that takes `exception` to its level.
static isakit_outcome run_take_exception(struct isakit_state *s) {
#define FIELD(name) .name = exception.name
#define TAKE_TO(level)                                                         \
  ({                                                                           \
    struct isakit_root_take_exception_el##level##_args a = {                   \
        FIELD(preferred_exception_return), FIELD(vect_offset_in),              \
        FIELD(exception_in_exceptype),     FIELD(exception_in_syndrome_iss),   \
        FIELD(exception_in_syndrome_iss2), FIELD(exception_in_vaddress),       \
        FIELD(exception_in_ipavalid),      FIELD(exception_in_ipaddress),      \
    };                                                                         \
    struct isakit_root_take_exception_el##level##_result r = {};               \
    isakit_root_take_exception_el##level(s, &a, &r);                           \
  })
#ifdef HAVE_EL3
  if (exception_level == 3)
    return TAKE_TO(3);
#endif
#ifdef HAVE_EL2
  if (exception_level == 2)
    return TAKE_TO(2);
#endif
#undef TAKE_TO
#undef FIELD
  struct isakit_root_take_exception_result r = {};
  return isakit_root_take_exception(s, &exception, &r);
}

// Takes the exception in `exception`.
static void take_exception(struct isakit_state *s) {
  uint64_t from = (uint64_t)s->PC;
  isakit_outcome outcome = run_take_exception(s);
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
#ifdef HAVE_EL2
  gic_set_line(INTID_HYPERVISOR_TIMER, timer_fires((uint64_t)s->CNTHP_CTL_EL2));
#endif
#ifdef HAVE_EL3
  gic_set_line(INTID_SECURE_TIMER, timer_fires((uint64_t)s->CNTPS_CTL_EL1));
#endif
}

#ifdef HAVE_EL2
// Whether a virtual interrupt of a type is pending for EL1, which the list
// registers or the bit `direct` of HCR_EL2 signal when the bit `route` sends
// the physical ones to EL2.
static int virtual_pending(const struct isakit_state *s, enum signal type,
                           uint64_t route, uint64_t direct) {
  int pending = !!(s->HCR_EL2 & direct);
#ifdef HAVE_VGIC
  pending |= vgic_signal() == type;
#endif
  return s->HCR_EL2 & route && pending;
}

static int virtual_irq(const struct isakit_state *s) {
  return virtual_pending(s, SIGNAL_IRQ, HCR_IMO, HCR_VI);
}

static int virtual_fiq(const struct isakit_state *s) {
  return virtual_pending(s, SIGNAL_FIQ, HCR_FMO, HCR_VF);
}

static int raises_virtual_serror(const struct isakit_state *s) {
  return (s->HCR_EL2 & (HCR_AMO | HCR_VSE)) == (HCR_AMO | HCR_VSE);
}

// Returns the root of the next virtual interrupt that EL0 or EL1 takes, or
// null.
static isakit_root_fn next_virtual(const struct isakit_state *s) {
  if (s->PSTATE.EL >= 2 || !el2_enabled() || s->HCR_EL2 & HCR_TGE)
    return NULL;
  if (raises_virtual_serror(s) && !s->PSTATE.A)
    return isakit_root_take_virtual_serror;
  if (virtual_irq(s) && !s->PSTATE.I)
    return isakit_root_take_virtual_irq;
  if (virtual_fiq(s) && !s->PSTATE.F)
    return isakit_root_take_virtual_fiq;
  return NULL;
}
#endif

int interrupt_pending(void) {
#ifdef HAVE_EL2
  if (cpu->PSTATE.EL < 2 && el2_enabled() && !(cpu->HCR_EL2 & HCR_TGE) &&
      (virtual_irq(cpu) || virtual_fiq(cpu) || raises_virtual_serror(cpu)))
    return 1;
#endif
  return gic_signal() != SIGNAL_NONE;
}

// Whether the processor takes a physical interrupt of a type that the bit
// `monitor` of SCR_EL3 routes to EL3, or `route` of HCR_EL2 to EL2. PSTATE does
// not mask an interrupt that goes to EL2 or EL3 from a lower level, and a level
// does not take one that goes to a lower one.
static int takes(const struct isakit_state *s, uint64_t monitor, uint64_t route,
                 int masked) {
#ifdef HAVE_EL3
  if (s->SCR_EL3 & monitor)
    return s->PSTATE.EL < 3 || !masked;
  if (s->PSTATE.EL == 3)
    return 0;
#endif
#ifdef HAVE_EL2
  if (el2_enabled() && s->HCR_EL2 & (route | HCR_TGE))
    return s->PSTATE.EL < 2 || !masked;
#endif
  (void)monitor, (void)route;
  return s->PSTATE.EL < 2 && !masked;
}

// Returns the root of the next physical interrupt that the processor takes, or
// null.
static isakit_root_fn next_physical(const struct isakit_state *s,
                                    enum signal signal) {
#ifndef HAVE_EL2
  enum { HCR_IMO, HCR_FMO };
#endif
#ifndef HAVE_EL3
  enum { SCR_IRQ, SCR_FIQ };
#endif
  if (signal == SIGNAL_IRQ && takes(s, SCR_IRQ, HCR_IMO, (int)s->PSTATE.I))
    return isakit_root_take_irq;
  if (signal == SIGNAL_FIQ && takes(s, SCR_FIQ, HCR_FMO, (int)s->PSTATE.F))
    return isakit_root_take_fiq;
  return NULL;
}

#ifdef ISAKIT_STATE_ISR_EL1
// Updates the register that shows the pending interrupts, which at EL1 are the
// virtual ones when HCR_EL2 routes the physical ones to EL2.
static void show_pending(struct isakit_state *s, enum signal physical) {
  int irq = physical == SIGNAL_IRQ, fiq = physical == SIGNAL_FIQ;
#ifdef HAVE_EL2
  int is_virtual = s->PSTATE.EL < 2 && el2_enabled();
  if (is_virtual && s->HCR_EL2 & HCR_IMO)
    irq = virtual_irq(s);
  if (is_virtual && s->HCR_EL2 & HCR_FMO)
    fiq = virtual_fiq(s);
#endif
  s->ISR_EL1 = irq << 7 | fiq << 6;
#ifdef HAVE_EL2
  if (is_virtual && raises_virtual_serror(s))
    s->ISR_EL1 |= 1 << 8;
#endif
}
#endif

// Takes the next interrupt that nothing masks. Returns whether the processor
// took one.
static int take_interrupt(struct isakit_state *s) {
#ifdef HAVE_VGIC
  vgic_update();
#endif
  interrupts_changed = 0;
  enum signal signal = gic_signal();
#ifdef ISAKIT_STATE_ISR_EL1
  show_pending(s, signal);
#endif
  isakit_root_fn root = next_physical(s, signal);
#ifdef HAVE_EL2
  if (!root)
    root = next_virtual(s);
#endif
  if (!root)
    return 0;
  take(s, root);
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
  if (interrupt_pending())
    return;
  uint64_t now = counter(s), offset = 0;
#ifdef HAVE_EL2
  offset = (uint64_t)s->CNTVOFF_EL2;
#endif
  uint64_t ticks = ticks_until((uint64_t)s->CNTV_CTL_EL0,
                               (uint64_t)s->CNTV_CVAL_EL0, now - offset);
  uint64_t other =
      ticks_until((uint64_t)s->CNTP_CTL_EL0, (uint64_t)s->CNTP_CVAL_EL0, now);
  if (other < ticks)
    ticks = other;
#ifdef HAVE_EL2
  other =
      ticks_until((uint64_t)s->CNTHP_CTL_EL2, (uint64_t)s->CNTHP_CVAL_EL2, now);
  if (other < ticks)
    ticks = other;
#endif
#ifdef HAVE_EL3
  other =
      ticks_until((uint64_t)s->CNTPS_CTL_EL1, (uint64_t)s->CNTPS_CVAL_EL1, now);
  if (other < ticks)
    ticks = other;
#endif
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

// Whether the exception of the current instruction is a call to firmware.
// Without EL3, the model has no Exception level that serves one, so the
// instruction is UNDEFINED in it. EL2 serves an HVC when there is one, and an
// SMC that it traps.
static int calls_firmware(const struct isakit_state *s) {
#ifdef HAVE_EL3
  return (void)s, 0;
#endif
#ifndef HAVE_EL2
  if (current_instruction == INSTR_HVC_0)
    return s->PSTATE.EL != 0;
#endif
  return s->PSTATE.EL && current_instruction == INSTR_SMC_0 &&
         exception.exception_in_exceptype == ISAKIT_Exception_Uncategorized;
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
  if (outcome == ISAKIT_OUTCOME_Undecoded)
    outcome = isakit_root_undefined(s, instr);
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
