//===- gic.c - Interrupt controller of the AArch64 system runtime ---------===//
//
// A GICv3 with one Security state, affinity routing, and no LPIs, which sends
// every interrupt to the one processor. The runtime implements the
// Distributor, the Redistributor, and the registers of the CPU interface that
// acknowledge, end, and generate interrupts. The model holds the other
// registers of the CPU interface.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#include <string.h>

// The SGIs, the PPIs, and 32 SPIs.
#define INTERRUPTS 64
#define WORDS (INTERRUPTS / 32)

#define INTID_NONE 1023
#define PRIORITY_IDLE 0xff
// The implemented bits of a priority.
#define PRIORITY_MASK 0xf8

#define CTLR_ENABLE_GROUP0 1
#define CTLR_ENABLE_GROUP1 2
// Affinity routing and a single Security state, which are fixed.
#define CTLR_FIXED 0x50

// The bits of each register hold an interrupt each, except those of `config`,
// where the upper of two bits is set for an edge-triggered interrupt.
static struct {
  uint32_t control;
  uint32_t group[WORDS], enabled[WORDS], pending[WORDS], active[WORDS];
  uint32_t line[WORDS];
  uint32_t config[2 * WORDS];
  uint8_t priority[INTERRUPTS];
  uint64_t route[INTERRUPTS];
  uint32_t waker;
} gic;

// The interrupts that the processor has acknowledged and whose priority it has
// not dropped, the last of which it runs.
static struct {
  uint16_t intid;
  uint8_t priority;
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

static int group_enabled(int group) {
  if (!(gic.control & (group ? CTLR_ENABLE_GROUP1 : CTLR_ENABLE_GROUP0)))
    return 0;
#if defined(ISAKIT_STATE_ICC_IGRPEN0_EL1) &&                                   \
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
      if (is_pending(intid) && group_enabled(bit(gic.group, intid)) &&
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
  if (intid == INTID_NONE || gic.priority[intid] >= priority_mask() ||
      gic.priority[intid] >= running_priority())
    return INTID_NONE;
  return intid;
}

enum signal gic_signal(void) {
  unsigned intid = signaled();
  if (intid == INTID_NONE)
    return SIGNAL_NONE;
  return bit(gic.group, intid) ? SIGNAL_IRQ : SIGNAL_FIQ;
}

// Acknowledges the signaled interrupt of a group, and returns its INTID.
static __attribute__((unused)) unsigned acknowledge(int group) {
  unsigned intid = signaled();
  if (intid == INTID_NONE || bit(gic.group, intid) != group)
    return INTID_NONE;
  gic.active[intid / 32] |= UINT32_C(1) << intid % 32;
  gic.pending[intid / 32] &= ~(UINT32_C(1) << intid % 32);
  running[running_count].intid = (uint16_t)intid;
  running[running_count++].priority = gic.priority[intid];
  interrupts_changed = 1;
  return intid;
}

static __attribute__((unused)) void deactivate(unsigned intid) {
  if (intid < INTERRUPTS)
    gic.active[intid / 32] &= ~(UINT32_C(1) << intid % 32);
  interrupts_changed = 1;
}

// Whether the end of an interrupt only drops its priority, as EOImode of
// ICC_CTLR_EL1 selects.
static __attribute__((unused)) int separate_deactivation(void) {
#ifdef ISAKIT_STATE_ICC_CTLR_EL1
  return cpu->ICC_CTLR_EL1 >> 1 & 1;
#else
  return 0;
#endif
}

static __attribute__((unused)) void end_interrupt(unsigned intid) {
  if (intid >= INTERRUPTS || !running_count)
    return;
  --running_count;
  if (!separate_deactivation())
    deactivate(intid);
  interrupts_changed = 1;
}

// Generates the SGI of a write to ICC_SGI1R_EL1 or ICC_SGI0R_EL1, whose target
// list selects processor 0 of cluster 0.0.0. The mode that targets every other
// processor reaches none.
static __attribute__((unused)) void generate_sgi(uint64_t value, int group) {
  unsigned intid = value >> 24 & 0xf;
  uint64_t affinity = value & UINT64_C(0x00ff00ff00ff0000);
  if (value >> 40 & 1 || affinity || !(value & 1) ||
      bit(gic.group, intid) != group)
    return;
  gic.pending[0] |= UINT32_C(1) << intid;
  interrupts_changed = 1;
}

#ifdef ISAKIT_CUT_ICC_IAR0_EL1
ISAKIT_CUT_ICC_IAR0_EL1 {
  (void)s;
  return acknowledge(0);
}
#endif
#ifdef ISAKIT_CUT_ICC_IAR1_EL1
ISAKIT_CUT_ICC_IAR1_EL1 {
  (void)s;
  return acknowledge(1);
}
#endif
#ifdef ISAKIT_CUT_ICC_HPPIR0_EL1
ISAKIT_CUT_ICC_HPPIR0_EL1 {
  (void)s;
  unsigned intid = highest_pending();
  return intid != INTID_NONE && !bit(gic.group, intid) ? intid : INTID_NONE;
}
#endif
#ifdef ISAKIT_CUT_ICC_HPPIR1_EL1
ISAKIT_CUT_ICC_HPPIR1_EL1 {
  (void)s;
  unsigned intid = highest_pending();
  return intid != INTID_NONE && bit(gic.group, intid) ? intid : INTID_NONE;
}
#endif
#ifdef ISAKIT_CUT_ICC_RPR_EL1
ISAKIT_CUT_ICC_RPR_EL1 {
  (void)s;
  return running_priority();
}
#endif
#ifdef ISAKIT_CUT_ICC_EOIR0_EL1_set
ISAKIT_CUT_ICC_EOIR0_EL1_set {
  (void)s;
  end_interrupt((unsigned)a0 & 0xffffff);
}
#endif
#ifdef ISAKIT_CUT_ICC_EOIR1_EL1_set
ISAKIT_CUT_ICC_EOIR1_EL1_set {
  (void)s;
  end_interrupt((unsigned)a0 & 0xffffff);
}
#endif
#ifdef ISAKIT_CUT_ICC_DIR_EL1_set
ISAKIT_CUT_ICC_DIR_EL1_set {
  (void)s;
  if (separate_deactivation())
    deactivate((unsigned)a0 & 0xffffff);
}
#endif
#ifdef ISAKIT_CUT_ICC_SGI0R_EL1_set
ISAKIT_CUT_ICC_SGI0R_EL1_set {
  (void)s;
  generate_sgi((uint64_t)a0, 0);
}
#endif
#ifdef ISAKIT_CUT_ICC_SGI1R_EL1_set
ISAKIT_CUT_ICC_SGI1R_EL1_set {
  (void)s;
  generate_sgi((uint64_t)a0, 1);
}
#endif
#ifdef ISAKIT_CUT_ICC_ASGI1R_EL1_set
// The interrupts of the other Security state do not exist.
ISAKIT_CUT_ICC_ASGI1R_EL1_set { (void)s, (void)a0; }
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

// Returns the state that a register at an offset holds for the 32 interrupts
// of its word, or null.
static uint32_t *state_of(unsigned offset) {
  unsigned word = offset % 0x80 / 4;
  if (offset < GROUP || offset >= PRIORITY || word >= WORDS)
    return NULL;
  switch (offset & ~0x7fu) {
  case GROUP:
    return &gic.group[word];
  case SET_ENABLE:
  case CLEAR_ENABLE:
    return &gic.enabled[word];
  case SET_PENDING:
  case CLEAR_PENDING:
    return &gic.pending[word];
  default:
    return &gic.active[word];
  }
}

static uint32_t read_interrupts(unsigned offset) {
  uint32_t *state = state_of(offset);
  if (state) {
    uint32_t value = *state;
    if ((offset & ~0xffu) == SET_PENDING)
      for (unsigned i = 0; i < 32; ++i)
        value |= (uint32_t)is_pending(offset % 0x80 * 8 + i) << i;
    return value;
  }
  uint32_t value = 0;
  if (offset - PRIORITY < INTERRUPTS)
    memcpy(&value, gic.priority + (offset - PRIORITY), 4);
  else if (offset - CONFIG < sizeof gic.config)
    value = gic.config[(offset - CONFIG) / 4];
  return value;
}

static void write_interrupts(unsigned offset, uint32_t value) {
  uint32_t *state = state_of(offset);
  if (state) {
    // The registers from ISENABLER on set bits, and the next ones clear them.
    if ((offset & ~0x7fu) == GROUP)
      *state = value;
    else if (offset & 0x80)
      *state &= ~value;
    else
      *state |= value;
  } else if (offset - PRIORITY < INTERRUPTS) {
    value &= PRIORITY_MASK * UINT32_C(0x01010101);
    memcpy(gic.priority + (offset - PRIORITY), &value, 4);
  } else if (offset - CONFIG < sizeof gic.config && offset != CONFIG) {
    gic.config[(offset - CONFIG) / 4] = value & 0xaaaaaaaa;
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

static uint32_t distributor_read(unsigned offset) {
  if (offset == GICD_CTLR)
    return gic.control | CTLR_FIXED;
  // The number of interrupts, and 16 bits of INTID.
  if (offset == GICD_TYPER)
    return (WORDS - 1) | 15 << 19;
  if (offset == PIDR2)
    return PIDR2_GICV3;
  if (offset - GICD_IROUTER < sizeof gic.route)
    return (uint32_t)(gic.route[(offset - GICD_IROUTER) / 8] >>
                      (offset & 4) * 8);
  // The registers of the interrupts of the Redistributor are RES0.
  return offset >= GROUP && offset < 0x1000 ? read_interrupts(offset) : 0;
}

static void distributor_write(unsigned offset, uint32_t value) {
  if (offset == GICD_CTLR) {
    gic.control = value & (CTLR_ENABLE_GROUP0 | CTLR_ENABLE_GROUP1);
  } else if (offset - GICD_IROUTER < sizeof gic.route) {
    uint64_t *route = &gic.route[(offset - GICD_IROUTER) / 8];
    unsigned shift = (offset & 4) * 8;
    *route = (*route & ~(UINT64_C(0xffffffff) << shift)) | (uint64_t)value
                                                               << shift;
  } else if (offset >= GROUP && offset < 0x1000) {
    write_interrupts(offset, value);
  }
}

static uint32_t redistributor_read(unsigned offset) {
  // The last Redistributor, whose processor has the affinity 0.0.0.0.
  if (offset == GICR_TYPER)
    return 1 << 4;
  if (offset == GICR_WAKER)
    return gic.waker;
  if (offset == PIDR2)
    return PIDR2_GICV3;
  return offset >= GICR_SGI_BASE + GROUP
             ? read_interrupts(offset - GICR_SGI_BASE)
             : 0;
}

static void redistributor_write(unsigned offset, uint32_t value) {
  // ChildrenAsleep follows ProcessorSleep.
  if (offset == GICR_WAKER)
    gic.waker = value & 2 ? 6 : 0;
  else if (offset >= GICR_SGI_BASE + GROUP)
    write_interrupts(offset - GICR_SGI_BASE, value);
}

// Whether a register at an offset holds the state of interrupts of the other
// of the two components.
static int is_shared(unsigned offset) {
  if (offset - PRIORITY < INTERRUPTS)
    return offset - PRIORITY < 32;
  if (offset - CONFIG < 0x100)
    return offset - CONFIG < 8;
  return offset >= GROUP && offset < PRIORITY && offset % 0x80 < 4;
}

static uint32_t read_word(uint64_t address) {
  if (address - GICD_BASE < GICD_SIZE) {
    unsigned offset = (unsigned)(address - GICD_BASE);
    return is_shared(offset) ? 0 : distributor_read(offset);
  }
  unsigned offset = (unsigned)(address - GICR_BASE);
  return offset >= GICR_SGI_BASE + GROUP && offset != GICR_SGI_BASE + PIDR2 &&
                 !is_shared(offset - GICR_SGI_BASE)
             ? 0
             : redistributor_read(offset);
}

static void write_word(uint64_t address, uint32_t value) {
  if (address - GICD_BASE < GICD_SIZE) {
    unsigned offset = (unsigned)(address - GICD_BASE);
    if (!is_shared(offset))
      distributor_write(offset, value);
    return;
  }
  unsigned offset = (unsigned)(address - GICR_BASE);
  if (offset < GICR_SGI_BASE || is_shared(offset - GICR_SGI_BASE))
    redistributor_write(offset, value);
}

// Whether the registers of an address have accesses of a byte, which only
// those of priorities do.
static int is_priority(uint64_t address) {
  uint64_t offset = address - GICD_BASE < GICD_SIZE
                        ? address - GICD_BASE
                        : address - GICR_BASE - GICR_SGI_BASE;
  return offset - PRIORITY < INTERRUPTS;
}

int gic_read(uint64_t address, unsigned size, uint64_t *value) {
  if (size == 1 && is_priority(address)) {
    *value = read_word(address & ~UINT64_C(3)) >> address % 4 * 8 & 0xff;
    return 1;
  }
  if (size < 4 || address % size)
    return 0;
  *value = read_word(address);
  if (size == 8)
    *value |= (uint64_t)read_word(address + 4) << 32;
  return 1;
}

int gic_write(uint64_t address, unsigned size, uint64_t value) {
  if (size == 1 && is_priority(address)) {
    uint64_t word = address & ~UINT64_C(3);
    unsigned shift = address % 4 * 8;
    write_word(word, (read_word(word) & ~(UINT32_C(0xff) << shift)) |
                         (uint32_t)(value & 0xff) << shift);
    return 1;
  }
  if (size < 4 || address % size)
    return 0;
  write_word(address, (uint32_t)value);
  if (size == 8)
    write_word(address + 4, (uint32_t)(value >> 32));
  return 1;
}
