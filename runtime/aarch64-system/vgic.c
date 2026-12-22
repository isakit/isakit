//===- vgic.c - Virtual interrupts of the AArch64 system runtime ----------===//
//
// The virtual CPU interface of the GICv3, whose interrupts are in the list
// registers. The model holds the ICH registers that a hypervisor writes, and
// the runtime implements the ICV registers, which are views of them for EL1,
// and the ICH registers that report the state of the list registers.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#if !defined(HAVE_VGIC) &&                                                     \
    (defined(ISAKIT_CUT_ICV_IAR0_EL1) || defined(ISAKIT_CUT_ICV_IAR1_EL1))
#error "a model with EL2 and the ICC registers needs the ICH registers"
#endif

#ifdef HAVE_VGIC

// A model has the cuts of the registers that its instructions access.
#pragma GCC diagnostic ignored "-Wunused-function"

#define LIST_REGISTERS 4
#define INTID_NONE 1023
#define INTID_FIRST_LPI 8192
#define PRIORITY_IDLE 0xff
#define PRIORITY_MASK 0xf8
// The bits of a priority below those of its level of preemption.
#define PREEMPTION_SHIFT 3

// The fields of a list register.
#define LR_PENDING (UINT64_C(1) << 62)
#define LR_ACTIVE (UINT64_C(1) << 63)
#define LR_STATE (LR_PENDING | LR_ACTIVE)
#define LR_HW (UINT64_C(1) << 61)
#define LR_EOI (UINT64_C(1) << 41)

// The fields of ICH_HCR_EL2.
#define HCR_ENABLE 1
#define HCR_UNDERFLOW (1 << 1)
#define HCR_LR_NOT_PRESENT (1 << 2)
#define HCR_NO_PENDING (1 << 3)
#define HCR_GROUP0_ENABLED (1 << 4)
#define HCR_GROUP0_DISABLED (1 << 5)
#define HCR_GROUP1_ENABLED (1 << 6)
#define HCR_GROUP1_DISABLED (1 << 7)
#define HCR_EOI_COUNT_SHIFT 27

// The fields of ICH_VMCR_EL2.
#define VMCR_FIQ_ENABLE (1 << 3)
#define VMCR_COMMON_BPR (1 << 4)
#define VMCR_EOI_MODE (1 << 9)
#define VMCR_BPR1_SHIFT 18
#define VMCR_BPR0_SHIFT 21
#define VMCR_PMR_SHIFT 24

static uint64_t list_register(unsigned i) {
  return (uint64_t)cpu->ICH_LR_EL2.e[i];
}

static unsigned intid_of(uint64_t lr) { return (unsigned)lr; }
static int group_of(uint64_t lr) { return lr >> 60 & 1; }
static unsigned priority_of(uint64_t lr) { return lr >> 48 & PRIORITY_MASK; }

static uint32_t vmcr(void) { return (uint32_t)cpu->ICH_VMCR_EL2; }

static void set_vmcr(unsigned shift, uint32_t mask, uint64_t value) {
  cpu->ICH_VMCR_EL2 = (vmcr() & ~(mask << shift)) | ((uint32_t)value & mask)
                                                        << shift;
  interrupts_changed = 1;
}

static int group_enabled(int group) { return vmcr() >> group & 1; }

static int separate_deactivation(void) { return !!(vmcr() & VMCR_EOI_MODE); }

static unsigned own_binary_point(int group) {
  return vmcr() >> (group ? VMCR_BPR1_SHIFT : VMCR_BPR0_SHIFT) & 7;
}

static unsigned binary_point(int group) {
  if (!group || !(vmcr() & VMCR_COMMON_BPR))
    return own_binary_point(group);
  unsigned value = own_binary_point(0) + 1;
  return value > 7 ? 7 : value;
}

// The bits of a priority that decide whether an interrupt of a group preempts
// another one.
static unsigned preemption_mask(int group) {
  unsigned shift = group && !(vmcr() & VMCR_COMMON_BPR)
                       ? own_binary_point(1)
                       : own_binary_point(0) + 1;
  return 0xffu << shift & 0xff;
}

static uint32_t active_priorities(void) {
  return (uint32_t)(cpu->ICH_AP0R_EL2.e[0] | cpu->ICH_AP1R_EL2.e[0]);
}

static unsigned running_priority(void) {
  uint32_t active = active_priorities();
  return active ? (unsigned)__builtin_ctz(active) << PREEMPTION_SHIFT
                : PRIORITY_IDLE;
}

// Drops the running priority, and returns it.
static unsigned drop_priority(void) {
  unsigned priority = running_priority();
  if (priority == PRIORITY_IDLE)
    return priority;
  isakit_b64 level = UINT64_C(1) << (priority >> PREEMPTION_SHIFT);
  if (cpu->ICH_AP0R_EL2.e[0] & level)
    cpu->ICH_AP0R_EL2.e[0] &= ~level;
  else
    cpu->ICH_AP1R_EL2.e[0] &= ~level;
  return priority;
}

// Returns the list register of the pending interrupt of the highest priority
// among those of the enabled groups, or -1.
static int highest_pending(void) {
  int best = -1;
  for (unsigned i = 0; i < LIST_REGISTERS; ++i) {
    uint64_t lr = list_register(i);
    if ((lr & LR_STATE) == LR_PENDING && group_enabled(group_of(lr)) &&
        (best < 0 || priority_of(lr) < priority_of(list_register(best))))
      best = (int)i;
  }
  return best;
}

// Returns the list register of the interrupt that the interface signals, or -1.
static int signaled(void) {
  int i = highest_pending();
  if (i < 0 || !(cpu->ICH_HCR_EL2 & HCR_ENABLE))
    return -1;
  uint64_t lr = list_register(i);
  unsigned running = running_priority();
  unsigned mask = preemption_mask(group_of(lr));
  if (priority_of(lr) >= (vmcr() >> VMCR_PMR_SHIFT & PRIORITY_MASK) ||
      (running != PRIORITY_IDLE &&
       (priority_of(lr) & mask) >= (running & mask)))
    return -1;
  return i;
}

enum signal vgic_signal(void) {
  int i = signaled();
  if (i < 0)
    return SIGNAL_NONE;
  return group_of(list_register(i)) ? SIGNAL_IRQ : SIGNAL_FIQ;
}

// Returns the list registers whose interrupt ended and asked for a maintenance
// interrupt.
static uint64_t ended(void) {
  uint64_t value = 0;
  for (unsigned i = 0; i < LIST_REGISTERS; ++i)
    value |=
        (uint64_t)((list_register(i) & (LR_STATE | LR_HW | LR_EOI)) == LR_EOI)
        << i;
  return value;
}

// Returns the reasons for a maintenance interrupt, as ICH_MISR_EL2 has them.
// Each one but the first has the position of its enable in ICH_HCR_EL2.
static uint64_t maintenance(void) {
  unsigned valid = 0, pending = 0;
  for (unsigned i = 0; i < LIST_REGISTERS; ++i) {
    uint64_t state = list_register(i) & LR_STATE;
    valid += state != 0;
    pending += state == LR_PENDING;
  }
  uint64_t hcr = (uint64_t)cpu->ICH_HCR_EL2, reasons = 0;
  if (valid < 2)
    reasons |= HCR_UNDERFLOW;
  if (hcr >> HCR_EOI_COUNT_SHIFT & 31)
    reasons |= HCR_LR_NOT_PRESENT;
  if (!pending)
    reasons |= HCR_NO_PENDING;
  reasons |= group_enabled(0) ? HCR_GROUP0_ENABLED : HCR_GROUP0_DISABLED;
  reasons |= group_enabled(1) ? HCR_GROUP1_ENABLED : HCR_GROUP1_DISABLED;
  return (reasons & hcr) | (ended() != 0);
}

void vgic_update(void) {
  // The number of levels of preemption determines the minimum of each binary
  // point. Group 0 always signals an FIQ.
  if (own_binary_point(0) < PREEMPTION_SHIFT - 1)
    set_vmcr(VMCR_BPR0_SHIFT, 7, PREEMPTION_SHIFT - 1);
  if (own_binary_point(1) < PREEMPTION_SHIFT)
    set_vmcr(VMCR_BPR1_SHIFT, 7, PREEMPTION_SHIFT);
  cpu->ICH_VMCR_EL2 |= VMCR_FIQ_ENABLE;
  gic_set_line(INTID_MAINTENANCE,
               cpu->ICH_HCR_EL2 & HCR_ENABLE && maintenance());
}

// Acknowledges the signaled interrupt of a group, and returns its INTID.
static unsigned acknowledge(int group) {
  int i = signaled();
  if (i < 0 || group_of(list_register(i)) != group)
    return INTID_NONE;
  uint64_t lr = list_register(i);
  unsigned level =
      (priority_of(lr) & preemption_mask(group)) >> PREEMPTION_SHIFT;
  if (group)
    cpu->ICH_AP1R_EL2.e[0] |= UINT64_C(1) << level;
  else
    cpu->ICH_AP0R_EL2.e[0] |= UINT64_C(1) << level;
  cpu->ICH_LR_EL2.e[i] = lr ^ LR_STATE;
  interrupts_changed = 1;
  return intid_of(lr);
}

static unsigned pending_intid(int group) {
  int i = highest_pending();
  return i >= 0 && group_of(list_register(i)) == group
             ? intid_of(list_register(i))
             : INTID_NONE;
}

// Returns the list register of an active interrupt, or -1.
static int find_active(unsigned intid) {
  for (unsigned i = 0; i < LIST_REGISTERS; ++i)
    if (list_register(i) & LR_ACTIVE && intid_of(list_register(i)) == intid)
      return (int)i;
  return -1;
}

// Ends the activity of the interrupt of a list register, and of the physical
// interrupt that it stands for. ICH_HCR_EL2 counts the interrupts that no list
// register has.
static void deactivate(int i) {
  if (i < 0) {
    uint32_t hcr = (uint32_t)cpu->ICH_HCR_EL2;
    cpu->ICH_HCR_EL2 = hcr + (UINT32_C(1) << HCR_EOI_COUNT_SHIFT);
  } else {
    uint64_t lr = list_register(i);
    cpu->ICH_LR_EL2.e[i] = lr & ~LR_ACTIVE;
    if (lr & LR_HW)
      gic_deactivate(lr >> 32 & 0x1fff);
  }
  interrupts_changed = 1;
}

static int is_special(unsigned intid) {
  return intid >= 1020 && intid < INTID_FIRST_LPI;
}

static void end_interrupt(unsigned intid, int group) {
  if (is_special(intid))
    return;
  unsigned priority = drop_priority();
  interrupts_changed = 1;
  if (priority == PRIORITY_IDLE)
    return;
  int i = find_active(intid);
  if (i < 0) {
    if (!separate_deactivation() && intid < INTID_FIRST_LPI)
      deactivate(i);
    return;
  }
  uint64_t lr = list_register(i);
  if (group_of(lr) == group &&
      (priority_of(lr) & preemption_mask(group)) == priority &&
      (!separate_deactivation() || intid >= INTID_FIRST_LPI))
    deactivate(i);
}

#ifdef ISAKIT_CUT_ICH_MISR_EL2
ISAKIT_CUT_ICH_MISR_EL2 {
  (void)s;
  return maintenance();
}
#endif
#ifdef ISAKIT_CUT_ICH_EISR_EL2
ISAKIT_CUT_ICH_EISR_EL2 {
  (void)s;
  return ended();
}
#endif
#ifdef ISAKIT_CUT_ICH_ELRSR_EL2
// The list registers that hold no interrupt and no request for maintenance.
ISAKIT_CUT_ICH_ELRSR_EL2 {
  (void)s;
  uint64_t value = 0;
  for (unsigned i = 0; i < LIST_REGISTERS; ++i)
    value |= (uint64_t) !(list_register(i) & LR_STATE) << i;
  return value & ~ended();
}
#endif
#ifdef ISAKIT_CUT_ICV_IAR0_EL1
ISAKIT_CUT_ICV_IAR0_EL1 {
  (void)s;
  return acknowledge(0);
}
#endif
#ifdef ISAKIT_CUT_ICV_HPPIR0_EL1
ISAKIT_CUT_ICV_HPPIR0_EL1 {
  (void)s;
  return pending_intid(0);
}
#endif
#ifdef ISAKIT_CUT_ICV_EOIR0_EL1_set
ISAKIT_CUT_ICV_EOIR0_EL1_set {
  (void)s;
  end_interrupt((unsigned)a0 & 0xffffff, 0);
}
#endif
#ifdef ISAKIT_CUT_ICV_IGRPEN0_EL1
ISAKIT_CUT_ICV_IGRPEN0_EL1 {
  (void)s;
  return group_enabled(0);
}
#endif
#ifdef ISAKIT_CUT_ICV_IGRPEN0_EL1_set
ISAKIT_CUT_ICV_IGRPEN0_EL1_set {
  (void)s;
  set_vmcr(0, 1, (uint64_t)a0);
}
#endif
#ifdef ISAKIT_CUT_ICV_BPR0_EL1
ISAKIT_CUT_ICV_BPR0_EL1 {
  (void)s;
  return binary_point(0);
}
#endif
#ifdef ISAKIT_CUT_ICV_AP0R_EL1
ISAKIT_CUT_ICV_AP0R_EL1 { return a0 ? 0 : s->ICH_AP0R_EL2.e[0]; }
#endif
#ifdef ISAKIT_CUT_ICV_AP0R_EL1_set
ISAKIT_CUT_ICV_AP0R_EL1_set {
  if (!a1)
    s->ICH_AP0R_EL2.e[0] = (uint32_t)a0;
  interrupts_changed = 1;
}
#endif
#ifdef ISAKIT_CUT_ICV_IAR1_EL1
ISAKIT_CUT_ICV_IAR1_EL1 {
  (void)s;
  return acknowledge(1);
}
#endif
#ifdef ISAKIT_CUT_ICV_HPPIR1_EL1
ISAKIT_CUT_ICV_HPPIR1_EL1 {
  (void)s;
  return pending_intid(1);
}
#endif
#ifdef ISAKIT_CUT_ICV_EOIR1_EL1_set
ISAKIT_CUT_ICV_EOIR1_EL1_set {
  (void)s;
  end_interrupt((unsigned)a0 & 0xffffff, 1);
}
#endif
#ifdef ISAKIT_CUT_ICV_IGRPEN1_EL1
ISAKIT_CUT_ICV_IGRPEN1_EL1 {
  (void)s;
  return group_enabled(1);
}
#endif
#ifdef ISAKIT_CUT_ICV_IGRPEN1_EL1_set
ISAKIT_CUT_ICV_IGRPEN1_EL1_set {
  (void)s;
  set_vmcr(1, 1, (uint64_t)a0);
}
#endif
#ifdef ISAKIT_CUT_ICV_BPR1_EL1
ISAKIT_CUT_ICV_BPR1_EL1 {
  (void)s;
  return binary_point(1);
}
#endif
#ifdef ISAKIT_CUT_ICV_AP1R_EL1
ISAKIT_CUT_ICV_AP1R_EL1 { return a0 ? 0 : s->ICH_AP1R_EL2.e[0]; }
#endif
#ifdef ISAKIT_CUT_ICV_AP1R_EL1_set
ISAKIT_CUT_ICV_AP1R_EL1_set {
  if (!a1)
    s->ICH_AP1R_EL2.e[0] = (uint32_t)a0;
  interrupts_changed = 1;
}
#endif
#ifdef ISAKIT_CUT_ICV_BPR0_EL1_set
ISAKIT_CUT_ICV_BPR0_EL1_set {
  (void)s;
  set_vmcr(VMCR_BPR0_SHIFT, 7, (uint64_t)a0);
}
#endif
#ifdef ISAKIT_CUT_ICV_BPR1_EL1_set
// Group 1 has no binary point of its own while the groups have a common one.
ISAKIT_CUT_ICV_BPR1_EL1_set {
  (void)s;
  if (!(vmcr() & VMCR_COMMON_BPR))
    set_vmcr(VMCR_BPR1_SHIFT, 7, (uint64_t)a0);
}
#endif
#ifdef ISAKIT_CUT_ICV_DIR_EL1_set
ISAKIT_CUT_ICV_DIR_EL1_set {
  (void)s;
  unsigned intid = (unsigned)a0 & 0xffffff;
  if (separate_deactivation() && intid < 1020)
    deactivate(find_active(intid));
}
#endif
#ifdef ISAKIT_CUT_ICV_RPR_EL1
ISAKIT_CUT_ICV_RPR_EL1 {
  (void)s;
  return running_priority();
}
#endif
#ifdef ISAKIT_CUT_ICV_PMR_EL1
ISAKIT_CUT_ICV_PMR_EL1 {
  (void)s;
  return vmcr() >> VMCR_PMR_SHIFT & PRIORITY_MASK;
}
#endif
#ifdef ISAKIT_CUT_ICV_PMR_EL1_set
ISAKIT_CUT_ICV_PMR_EL1_set {
  (void)s;
  set_vmcr(VMCR_PMR_SHIFT, 0xff, (uint64_t)a0 & PRIORITY_MASK);
}
#endif
#ifdef ISAKIT_CUT_ICV_CTLR_EL1
// The mode of the ends of interrupts and the common binary point, with the five
// bits of a priority.
ISAKIT_CUT_ICV_CTLR_EL1 {
  (void)s;
  return 0x400 | separate_deactivation() << 1 | !!(vmcr() & VMCR_COMMON_BPR);
}
#endif
#ifdef ISAKIT_CUT_ICV_CTLR_EL1_set
ISAKIT_CUT_ICV_CTLR_EL1_set {
  (void)s;
  uint64_t value = (uint64_t)a0;
  set_vmcr(4, 1, value);
  set_vmcr(9, 1, value >> 1);
}
#endif

#endif
