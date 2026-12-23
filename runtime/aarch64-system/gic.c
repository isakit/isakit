//===- gic.c - Interrupt controller of the AArch64 system runtime ---------===//
//
// A GICv3 with affinity routing and no LPIs, which sends every interrupt to the
// one processor. It has two Security states when the processor has EL3, and one
// otherwise. The runtime implements the Distributor, the Redistributor, and the
// registers of the CPU interface that acknowledge, end, and generate
// interrupts. The model holds the other registers of the CPU interface.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#include <string.h>

// The SGIs, the PPIs, and 32 SPIs.
#define INTERRUPTS 64
#define WORDS (INTERRUPTS / 32)

// The special interrupts that ICC_IAR0_EL1 and ICC_HPPIR0_EL1 report at EL3,
// for one of the Secure and of the Non-secure Group 1, and the lack of an
// interrupt.
#define INTID_SECURE 1020
#define INTID_NONSECURE 1021
#define INTID_NONE 1023
#define PRIORITY_IDLE 0xff
// The implemented bits of a priority.
#define PRIORITY_MASK 0xf8

// The groups of interrupts. That of the Secure state only exists with two
// Security states.
enum group { GROUP0, GROUP1, GROUP1_SECURE };

// The bits of GICD_CTLR that enable a group.
#define CTLR_ENABLE(group) (1u << (group))
#define CTLR_ENABLE_GROUPS 7
// The affinity routing of both Security states, which is fixed.
#define CTLR_ARE_SECURE 0x10
#define CTLR_ARE_NONSECURE 0x20
// A single Security state, where the bit before is the affinity routing.
#define CTLR_DS 0x40
#define TYPER_TWO_STATES 0x400

// The bit of ICC_CTLR_EL1 that makes ICC_BPR0_EL1 serve both groups.
#define CTLR_CBPR 1

#ifdef HAVE_EL3
#define TWO_STATES true
#else
#define TWO_STATES false
#endif

// The bits of each register hold an interrupt each, except those of `config`,
// where the upper of two bits is set for an edge-triggered interrupt.
static struct {
  uint32_t control;
  uint32_t group[WORDS], modifier[WORDS];
  uint32_t enabled[WORDS], pending[WORDS], active[WORDS];
  uint32_t line[WORDS];
  uint32_t config[2 * WORDS];
  uint8_t priority[INTERRUPTS];
  uint64_t route[INTERRUPTS];
  uint32_t waker;
} gic;

// The interrupts that the processor has acknowledged and whose priority it has
// not dropped, the last of which it runs. A priority only has the bits that
// decide about preemption.
static struct {
  uint16_t intid;
  uint8_t priority;
  enum group group;
} running[INTERRUPTS];
static unsigned running_count;

void gic_init(void) {
  // The SGIs are edge-triggered.
  gic.config[0] = 0xaaaaaaaa;
  // ProcessorSleep and ChildrenAsleep.
  gic.waker = 6;
}

static int bit(const uint32_t *words, unsigned i) {
  return words[i / 32] >> i % 32 & 1;
}

static enum group group_of(unsigned intid) {
  if (bit(gic.group, intid))
    return GROUP1;
  return bit(gic.modifier, intid) ? GROUP1_SECURE : GROUP0;
}

// The Group 1 of the current Security state.
static enum group current_group1(void) {
  return TWO_STATES && is_secure() ? GROUP1_SECURE : GROUP1;
}

// Whether the registers for the interrupts of Group 0, or those for Group 1,
// reach the interrupts of a group. The Non-secure state only reaches its own
// group, and EL3 reaches every group.
static bool reaches(bool group1, enum group group) {
  if (group == GROUP0)
    return !group1 && (!TWO_STATES || is_secure());
  return group1 && (cpu->PSTATE.EL == 3 || group == current_group1());
}

static int is_edge(unsigned intid) {
  return gic.config[intid / 16] >> (intid % 16 * 2 + 1) & 1;
}

static int is_pending(unsigned intid) {
  return bit(gic.pending, intid) || (!is_edge(intid) && bit(gic.line, intid));
}

void gic_set_line(unsigned intid, int level) {
  if (bit(gic.line, intid) == level)
    return;
  gic.line[intid / 32] ^= UINT32_C(1) << intid % 32;
  if (level && is_edge(intid))
    gic.pending[intid / 32] |= UINT32_C(1) << intid % 32;
  interrupts_changed = 1;
}

static uint8_t running_priority(void) {
  return running_count ? running[running_count - 1].priority : PRIORITY_IDLE;
}

// The registers of the CPU interface that the model holds, or the values that
// signal every interrupt when no instruction accesses them.
static uint64_t priority_mask(void) {
#ifdef ISAKIT_STATE_ICC_PMR_EL1
  return (uint64_t)cpu->ICC_PMR_EL1 & PRIORITY_MASK;
#else
  return PRIORITY_IDLE;
#endif
}

// Returns the bits of a priority that decide whether an interrupt of a group
// preempts another one. The binary point of the Non-secure Group 1 is one more
// than the others for the same bits.
static unsigned preemption_mask(enum group group) {
  int point = 0;
#ifdef ISAKIT_STATE_ICC_BPR0_EL1
  point = (int)cpu->ICC_BPR0_EL1 & 7;
#endif
#if defined(ISAKIT_STATE_ICC_BPR1_EL1_S) &&                                    \
    defined(ISAKIT_STATE_ICC_BPR1_EL1_NS) &&                                   \
    defined(ISAKIT_STATE_ICC_CTLR_EL1_S) &&                                    \
    defined(ISAKIT_STATE_ICC_CTLR_EL1_NS)
  if (group == GROUP1_SECURE && !(cpu->ICC_CTLR_EL1_S & CTLR_CBPR))
    point = (int)cpu->ICC_BPR1_EL1_S & 7;
  if (group == GROUP1 && !(cpu->ICC_CTLR_EL1_NS & CTLR_CBPR))
    point = ((int)cpu->ICC_BPR1_EL1_NS & 7) - 1;
#elif defined(ISAKIT_STATE_ICC_BPR1_EL1) && defined(ISAKIT_STATE_ICC_CTLR_EL1)
  if (group == GROUP1 && !(cpu->ICC_CTLR_EL1 & CTLR_CBPR))
    point = ((int)cpu->ICC_BPR1_EL1 & 7) - 1;
#endif
  return 0xffu << (point + 1) & 0xff;
}

static int group_enabled(enum group group) {
  if (!(gic.control & CTLR_ENABLE(group)))
    return 0;
#if defined(ISAKIT_STATE_ICC_IGRPEN0_EL1) &&                                   \
    defined(ISAKIT_STATE_ICC_IGRPEN1_EL1_S) &&                                 \
    defined(ISAKIT_STATE_ICC_IGRPEN1_EL1_NS)
  if (group == GROUP0)
    return cpu->ICC_IGRPEN0_EL1 & 1;
  return (group == GROUP1 ? cpu->ICC_IGRPEN1_EL1_NS : cpu->ICC_IGRPEN1_EL1_S) &
         1;
#elif defined(ISAKIT_STATE_ICC_IGRPEN0_EL1) &&                                 \
    defined(ISAKIT_STATE_ICC_IGRPEN1_EL1)
  return (group ? cpu->ICC_IGRPEN1_EL1 : cpu->ICC_IGRPEN0_EL1) & 1;
#else
  return 1;
#endif
}

// Returns the pending interrupt of the highest priority among the enabled
// ones, or INTID_NONE. The mask and the running priority do not count.
static unsigned highest_pending(void) {
  unsigned best = INTID_NONE, priority = PRIORITY_IDLE;
  for (unsigned word = 0; word < WORDS; ++word) {
    uint32_t candidates = gic.enabled[word] & ~gic.active[word] &
                          (gic.pending[word] | gic.line[word]);
    for (; candidates; candidates &= candidates - 1) {
      unsigned intid = word * 32 + (unsigned)__builtin_ctz(candidates);
      if (is_pending(intid) && group_enabled(group_of(intid)) &&
          gic.priority[intid] < priority) {
        best = intid;
        priority = gic.priority[intid];
      }
    }
  }
  return best;
}

// Returns the interrupt that the GIC signals, or INTID_NONE.
static unsigned signaled(void) {
  unsigned intid = highest_pending();
  if (intid == INTID_NONE || gic.priority[intid] >= priority_mask())
    return INTID_NONE;
  unsigned mask = preemption_mask(group_of(intid));
  if (running_count &&
      (gic.priority[intid] & mask) >= (running_priority() & mask))
    return INTID_NONE;
  return intid;
}

enum signal gic_signal(void) {
  unsigned intid = signaled();
  if (intid == INTID_NONE)
    return SIGNAL_NONE;
  // An IRQ is for the Group 1 of the current Security state, and EL3 has none.
  if (TWO_STATES && cpu->PSTATE.EL == 3)
    return SIGNAL_FIQ;
  return group_of(intid) == current_group1() ? SIGNAL_IRQ : SIGNAL_FIQ;
}

// Returns what a register for the interrupts of Group 0 or of Group 1 reports
// for one.
static __attribute__((unused)) unsigned report(unsigned intid, bool group1) {
  if (intid == INTID_NONE || reaches(group1, group_of(intid)))
    return intid;
  if (!TWO_STATES || group1 || cpu->PSTATE.EL != 3)
    return INTID_NONE;
  return group_of(intid) == GROUP1 ? INTID_NONSECURE : INTID_SECURE;
}

// Acknowledges the signaled interrupt of Group 0 or of Group 1, and returns its
// INTID.
static __attribute__((unused)) unsigned acknowledge(bool group1) {
  unsigned intid = report(signaled(), group1);
  if (intid >= INTERRUPTS)
    return intid;
  gic.active[intid / 32] |= UINT32_C(1) << intid % 32;
  gic.pending[intid / 32] &= ~(UINT32_C(1) << intid % 32);
  running[running_count].intid = (uint16_t)intid;
  running[running_count].group = group_of(intid);
  running[running_count++].priority =
      gic.priority[intid] & preemption_mask(group_of(intid));
  interrupts_changed = 1;
  return intid;
}

// The Non-secure state only deactivates the interrupts of its own group.
void gic_deactivate(unsigned intid) {
  if (intid < INTERRUPTS &&
      (!TWO_STATES || is_secure() || group_of(intid) == GROUP1))
    gic.active[intid / 32] &= ~(UINT32_C(1) << intid % 32);
  interrupts_changed = 1;
}

// Whether the end of an interrupt only drops its priority, as EOImode of
// ICC_CTLR_EL1 or EOImode_EL3 of ICC_CTLR_EL3 selects.
static __attribute__((unused)) int separate_deactivation(void) {
#if defined(ISAKIT_STATE_ICC_CTLR_EL3) &&                                      \
    defined(ISAKIT_STATE_ICC_CTLR_EL1_S) &&                                    \
    defined(ISAKIT_STATE_ICC_CTLR_EL1_NS)
  if (cpu->PSTATE.EL == 3)
    return cpu->ICC_CTLR_EL3 >> 2 & 1;
  return (lower_is_secure() ? cpu->ICC_CTLR_EL1_S : cpu->ICC_CTLR_EL1_NS) >> 1 &
         1;
#elif defined(ISAKIT_STATE_ICC_CTLR_EL1)
  return cpu->ICC_CTLR_EL1 >> 1 & 1;
#else
  return 0;
#endif
}

static __attribute__((unused)) void end_interrupt(unsigned intid, bool group1) {
  if (intid >= INTERRUPTS || !running_count ||
      !reaches(group1, running[running_count - 1].group))
    return;
  --running_count;
  if (!separate_deactivation())
    gic_deactivate(intid);
  interrupts_changed = 1;
}

// Generates the SGI of a write to a register for the SGIs of a group, whose
// target list selects processor 0 of cluster 0.0.0. The mode that targets every
// other processor reaches none. The register for the Secure Group 1 also
// generates the SGIs of Group 0. The Non-secure state only generates those of
// its own group.
static __attribute__((unused)) void generate_sgi(uint64_t value,
                                                 enum group group) {
  unsigned intid = value >> 24 & 0xf;
  bool matches = group_of(intid) == group ||
                 (group == GROUP1_SECURE && group_of(intid) == GROUP0);
  uint64_t affinity = value & UINT64_C(0x00ff00ff00ff0000);
  if (value >> 40 & 1 || affinity || !(value & 1) || !matches ||
      (TWO_STATES && !is_secure() && group != GROUP1))
    return;
  gic.pending[0] |= UINT32_C(1) << intid;
  interrupts_changed = 1;
}

#ifdef ISAKIT_CUT_ICC_IAR0_EL1
ISAKIT_CUT_ICC_IAR0_EL1 {
  (void)s;
  return acknowledge(false);
}
#endif
#ifdef ISAKIT_CUT_ICC_IAR1_EL1
ISAKIT_CUT_ICC_IAR1_EL1 {
  (void)s;
  return acknowledge(true);
}
#endif
#ifdef ISAKIT_CUT_ICC_HPPIR0_EL1
ISAKIT_CUT_ICC_HPPIR0_EL1 {
  (void)s;
  return report(highest_pending(), false);
}
#endif
#ifdef ISAKIT_CUT_ICC_HPPIR1_EL1
ISAKIT_CUT_ICC_HPPIR1_EL1 {
  (void)s;
  return report(highest_pending(), true);
}
#endif
#ifdef ISAKIT_CUT_ICC_RPR_EL1
// The Non-secure state sees the lower half of the priorities, as the whole
// range, when EL3 takes the interrupts of Group 0.
ISAKIT_CUT_ICC_RPR_EL1 {
  (void)s;
  uint8_t priority = running_priority();
#ifdef HAVE_EL3
  if (!is_secure() && s->SCR_EL3 & SCR_FIQ && priority != PRIORITY_IDLE)
    return priority & 0x80 ? (uint8_t)(priority << 1) : 0;
#endif
  return priority;
}
#endif
#ifdef ISAKIT_CUT_ICC_EOIR0_EL1_set
ISAKIT_CUT_ICC_EOIR0_EL1_set {
  (void)s;
  end_interrupt((unsigned)a0 & 0xffffff, false);
}
#endif
#ifdef ISAKIT_CUT_ICC_EOIR1_EL1_set
ISAKIT_CUT_ICC_EOIR1_EL1_set {
  (void)s;
  end_interrupt((unsigned)a0 & 0xffffff, true);
}
#endif
#ifdef ISAKIT_CUT_ICC_DIR_EL1_set
ISAKIT_CUT_ICC_DIR_EL1_set {
  (void)s;
  unsigned intid = (unsigned)a0 & 0xffffff;
  if (intid >= INTERRUPTS || !separate_deactivation())
    return;
#ifdef HAVE_EL3
  // Only EL3 deactivates the interrupts that it takes.
  uint64_t route = group_of(intid) == GROUP0 ? SCR_FIQ : SCR_IRQ;
  if (s->PSTATE.EL < 3 && s->SCR_EL3 & route)
    return;
#endif
  gic_deactivate(intid);
}
#endif
#ifdef ISAKIT_CUT_ICC_SGI0R_EL1_set
ISAKIT_CUT_ICC_SGI0R_EL1_set {
  (void)s;
  generate_sgi((uint64_t)a0, GROUP0);
}
#endif
#ifdef ISAKIT_CUT_ICC_SGI1R_EL1_set
ISAKIT_CUT_ICC_SGI1R_EL1_set {
  (void)s;
  generate_sgi((uint64_t)a0, current_group1());
}
#endif
#ifdef ISAKIT_CUT_ICC_ASGI1R_EL1_set
// Generates the SGIs of the other Security state, or those of Group 0 when
// there is only one.
ISAKIT_CUT_ICC_ASGI1R_EL1_set {
  (void)s;
  enum group other = current_group1() == GROUP1 ? GROUP1_SECURE : GROUP1;
  generate_sgi((uint64_t)a0, TWO_STATES ? other : GROUP0);
}
#endif

// The offsets of the registers that hold a bit, two bits, or a byte for each
// interrupt. Those of interrupts 0 to 31 are in the second frame of the
// Redistributor, and the others in the Distributor.
enum {
  GROUP = 0x080,
  SET_ENABLE = 0x100,
  CLEAR_ENABLE = 0x180,
  SET_PENDING = 0x200,
  CLEAR_PENDING = 0x280,
  SET_ACTIVE = 0x300,
  CLEAR_ACTIVE = 0x380,
  PRIORITY = 0x400,
  CONFIG = 0xc00,
  GROUP_MODIFIER = 0xd00,
};

// Returns the interrupts of a word that an access of a Security state reaches,
// those of Group 1 for the Non-secure one.
static uint32_t reachable(unsigned word, bool secure) {
  return !TWO_STATES || secure ? UINT32_MAX : gic.group[word];
}

// Returns the state that a register at an offset holds for the 32 interrupts
// of its word, or null.
static uint32_t *state_of(unsigned offset) {
  unsigned word = offset % 0x80 / 4;
  if (word >= WORDS)
    return NULL;
  switch (offset & ~0x7fu) {
  case GROUP:
    return &gic.group[word];
  case GROUP_MODIFIER:
    return TWO_STATES ? &gic.modifier[word] : NULL;
  case SET_ENABLE:
  case CLEAR_ENABLE:
    return &gic.enabled[word];
  case SET_PENDING:
  case CLEAR_PENDING:
    return &gic.pending[word];
  case SET_ACTIVE:
  case CLEAR_ACTIVE:
    return &gic.active[word];
  default:
    return NULL;
  }
}

// Whether a register at an offset assigns interrupts to groups, which only the
// Secure state does when there are two.
static bool is_grouping(unsigned offset) {
  return (offset & ~0x7fu) == GROUP || (offset & ~0x7fu) == GROUP_MODIFIER;
}

static bool is_reachable(unsigned intid, bool secure) {
  return reachable(intid / 32, secure) >> intid % 32 & 1;
}

// Returns the fields of a register of two bits for each interrupt that an
// access reaches, as a mask of its value.
static uint32_t reachable_fields(unsigned intid, bool secure) {
  uint32_t mask = 0;
  for (unsigned i = 0; i < 16; ++i)
    if (is_reachable(intid + i, secure))
      mask |= UINT32_C(3) << i * 2;
  return mask;
}

// The Non-secure state sees the lower half of the priorities as the whole
// range.
static uint8_t read_priority(unsigned intid, bool secure) {
  if (!is_reachable(intid, secure))
    return 0;
  uint8_t priority = gic.priority[intid];
  return TWO_STATES && !secure ? (uint8_t)(priority << 1) : priority;
}

static void write_priority(unsigned intid, bool secure, uint8_t value) {
  if (!is_reachable(intid, secure))
    return;
  if (TWO_STATES && !secure)
    value = 0x80 | value >> 1;
  gic.priority[intid] = value & PRIORITY_MASK;
}

static uint32_t read_interrupts(unsigned offset, bool secure) {
  uint32_t *state = state_of(offset);
  if (state) {
    if (TWO_STATES && !secure && is_grouping(offset))
      return 0;
    uint32_t value = *state;
    if ((offset & ~0xffu) == SET_PENDING)
      for (unsigned i = 0; i < 32; ++i)
        value |= (uint32_t)is_pending(offset % 0x80 * 8 + i) << i;
    return value & reachable(offset % 0x80 / 4, secure);
  }
  uint32_t value = 0;
  if (offset - PRIORITY < INTERRUPTS) {
    for (unsigned i = 0; i < 4; ++i)
      value |= (uint32_t)read_priority(offset - PRIORITY + i, secure) << i * 8;
  } else if (offset - CONFIG < sizeof gic.config) {
    value = gic.config[(offset - CONFIG) / 4] &
            reachable_fields((offset - CONFIG) * 4, secure);
  }
  return value;
}

static void write_interrupts(unsigned offset, bool secure, uint32_t value) {
  uint32_t *state = state_of(offset);
  if (state) {
    if (is_grouping(offset)) {
      if (!TWO_STATES || secure)
        *state = value;
      return;
    }
    // The registers from ISENABLER on set bits, and the next ones clear them.
    value &= reachable(offset % 0x80 / 4, secure);
    if (offset & 0x80)
      *state &= ~value;
    else
      *state |= value;
  } else if (offset - PRIORITY < INTERRUPTS) {
    for (unsigned i = 0; i < 4; ++i)
      write_priority(offset - PRIORITY + i, secure, (uint8_t)(value >> i * 8));
  } else if (offset - CONFIG < sizeof gic.config && offset != CONFIG) {
    uint32_t *config = &gic.config[(offset - CONFIG) / 4];
    uint32_t mask =
        reachable_fields((offset - CONFIG) * 4, secure) & 0xaaaaaaaa;
    *config = (*config & ~mask) | (value & mask);
  }
}

// The identification register of a GICv3 at the end of each frame.
#define PIDR2 0xffe8
#define PIDR2_GICV3 0x3b

#define GICD_CTLR 0x0000
#define GICD_TYPER 0x0004
#define GICD_IROUTER 0x6000

#define GICR_TYPER 0x0008
#define GICR_WAKER 0x0014
#define GICR_SGI_BASE 0x10000

// GICD_CTLR has the bits of both Security states for the Secure one, and those
// of its own for the Non-secure one, where the affinity routing has another
// bit.
static uint32_t control_read(bool secure) {
  if (!TWO_STATES)
    return gic.control | CTLR_ARE_SECURE | CTLR_DS;
  if (secure)
    return gic.control | CTLR_ARE_SECURE | CTLR_ARE_NONSECURE;
  return (gic.control & CTLR_ENABLE(GROUP1)) | CTLR_ARE_SECURE;
}

static void control_write(bool secure, uint32_t value) {
  uint32_t mask = !TWO_STATES ? CTLR_ENABLE(GROUP0) | CTLR_ENABLE(GROUP1)
                  : secure    ? CTLR_ENABLE_GROUPS
                              : CTLR_ENABLE(GROUP1);
  gic.control = (gic.control & ~mask) | (value & mask);
}

// Returns the route of the interrupt of a register at an offset, or null when
// an access does not reach it.
static uint64_t *route_of(unsigned offset, bool secure) {
  unsigned intid = (offset - GICD_IROUTER) / 8;
  return intid < INTERRUPTS && is_reachable(intid, secure) ? &gic.route[intid]
                                                           : NULL;
}

static uint32_t distributor_read(unsigned offset, bool secure) {
  if (offset == GICD_CTLR)
    return control_read(secure);
  // The number of interrupts, and 16 bits of INTID.
  if (offset == GICD_TYPER)
    return (WORDS - 1) | 15 << 19 | (TWO_STATES ? TYPER_TWO_STATES : 0);
  if (offset == PIDR2)
    return PIDR2_GICV3;
  uint64_t *route = route_of(offset, secure);
  if (route)
    return (uint32_t)(*route >> (offset & 4) * 8);
  // The registers of the interrupts of the Redistributor are RES0.
  return offset >= GROUP && offset < 0x1000 ? read_interrupts(offset, secure)
                                            : 0;
}

static void distributor_write(unsigned offset, bool secure, uint32_t value) {
  uint64_t *route = route_of(offset, secure);
  if (offset == GICD_CTLR) {
    control_write(secure, value);
  } else if (route) {
    unsigned shift = (offset & 4) * 8;
    *route = (*route & ~(UINT64_C(0xffffffff) << shift)) | (uint64_t)value
                                                               << shift;
  } else if (offset >= GROUP && offset < 0x1000) {
    write_interrupts(offset, secure, value);
  }
}

static uint32_t redistributor_read(unsigned offset, bool secure) {
  // The last Redistributor, whose processor has the affinity 0.0.0.0.
  if (offset == GICR_TYPER)
    return 1 << 4;
  if (offset == GICR_WAKER)
    return !TWO_STATES || secure ? gic.waker : 0;
  if (offset == PIDR2)
    return PIDR2_GICV3;
  return offset >= GICR_SGI_BASE + GROUP
             ? read_interrupts(offset - GICR_SGI_BASE, secure)
             : 0;
}

static void redistributor_write(unsigned offset, bool secure, uint32_t value) {
  // ChildrenAsleep follows ProcessorSleep.
  if (offset == GICR_WAKER && (!TWO_STATES || secure))
    gic.waker = value & 2 ? 6 : 0;
  else if (offset >= GICR_SGI_BASE + GROUP)
    write_interrupts(offset - GICR_SGI_BASE, secure, value);
}

// Whether a register at an offset holds the state of interrupts of the other
// of the two components.
static int is_shared(unsigned offset) {
  if (offset - PRIORITY < INTERRUPTS)
    return offset - PRIORITY < 32;
  if (offset - CONFIG < 0x100)
    return offset - CONFIG < 8;
  return ((offset >= GROUP && offset < PRIORITY) ||
          (offset & ~0x7fu) == GROUP_MODIFIER) &&
         offset % 0x80 < 4;
}

static uint32_t read_word(uint64_t address, bool secure) {
  if (address - GICD_BASE < GICD_SIZE) {
    unsigned offset = (unsigned)(address - GICD_BASE);
    return is_shared(offset) ? 0 : distributor_read(offset, secure);
  }
  unsigned offset = (unsigned)(address - GICR_BASE);
  return offset >= GICR_SGI_BASE + GROUP && offset != GICR_SGI_BASE + PIDR2 &&
                 !is_shared(offset - GICR_SGI_BASE)
             ? 0
             : redistributor_read(offset, secure);
}

static void write_word(uint64_t address, bool secure, uint32_t value) {
  if (address - GICD_BASE < GICD_SIZE) {
    unsigned offset = (unsigned)(address - GICD_BASE);
    if (!is_shared(offset))
      distributor_write(offset, secure, value);
    return;
  }
  unsigned offset = (unsigned)(address - GICR_BASE);
  if (offset < GICR_SGI_BASE || is_shared(offset - GICR_SGI_BASE))
    redistributor_write(offset, secure, value);
}

// Whether the registers of an address have accesses of a byte, which only
// those of priorities do. Sets `intid` to the interrupt of the byte, or to
// INTID_NONE when the component does not hold its priority.
static bool is_priority(uint64_t address, unsigned *intid) {
  bool shared = address - GICD_BASE < GICD_SIZE;
  uint64_t index =
      address - (shared ? GICD_BASE : GICR_BASE + GICR_SGI_BASE) - PRIORITY;
  bool holds = index < INTERRUPTS && shared == (index >= 32);
  *intid = holds ? (unsigned)index : INTID_NONE;
  return index < INTID_SECURE;
}

int gic_read(uint64_t address, unsigned size, bool secure, uint64_t *value) {
  unsigned intid;
  if (size == 1 && is_priority(address, &intid)) {
    *value = intid == INTID_NONE ? 0 : read_priority(intid, secure);
    return 1;
  }
  if (size < 4 || address % size)
    return 0;
  *value = read_word(address, secure);
  if (size == 8)
    *value |= (uint64_t)read_word(address + 4, secure) << 32;
  return 1;
}

int gic_write(uint64_t address, unsigned size, bool secure, uint64_t value) {
  unsigned intid;
  if (size == 1 && is_priority(address, &intid)) {
    if (intid != INTID_NONE)
      write_priority(intid, secure, (uint8_t)value);
    return 1;
  }
  if (size < 4 || address % size)
    return 0;
  write_word(address, secure, (uint32_t)value);
  if (size == 8)
    write_word(address + 4, secure, (uint32_t)(value >> 32));
  return 1;
}
