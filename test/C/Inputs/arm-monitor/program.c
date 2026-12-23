// A monitor for the system runtime, which starts at EL3 and prints what it and
// the code that it runs in the Secure and the Non-secure state observe of
// exceptions, traps, address translation, and interrupts. It also runs on the
// virt machine of QEMU with EL3, EL2, and a GICv3, which does not follow the
// architecture in the cases that are left out with QEMU.

typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long uint64_t;

#ifdef QEMU
#define UNLESS_QEMU(...)
#else
#define UNLESS_QEMU(...) __VA_ARGS__
#endif

#define UART 0x09000000ul
#define SECURE_UART 0x09040000ul
#define SECURE_GPIO 0x090b0000ul
#define GICD 0x08000000ul
#define GICR 0x080a0000ul
#define SECURE_RAM 0x0e000000ul
#define PAGE 4096ul

// Reads a register, or 0 when the read is trapped.
#define READ(reg)                                                              \
  ({                                                                           \
    uint64_t value = 0;                                                        \
    __asm__ volatile("mrs %0, " #reg : "+r"(value));                           \
    value;                                                                     \
  })
#define WRITE(reg, value)                                                      \
  __asm__ volatile("msr " #reg ", %0\n\tisb" ::"r"((uint64_t)(value)))

// The registers whose names the assembler has only with an extension.
#define CNTPS_CTL_EL1 S3_7_C14_C2_1
#define CNTPS_CVAL_EL1 S3_7_C14_C2_2

static volatile uint32_t *reg32(uint64_t address) {
  return (volatile uint32_t *)address;
}

static void put(char c) { *reg32(UART) = (uint8_t)c; }

static void print(const char *s) {
  while (*s)
    put(*s++);
}

static void show(const char *name, uint64_t value) {
  print(name);
  put(' ');
  int shift = 60;
  while (shift && !(value >> shift))
    shift -= 4;
  for (; shift >= 0; shift -= 4)
    put("0123456789abcdef"[value >> shift & 15]);
  put('\n');
}

extern char lower_stack_top[], run_done[];
void run(uint64_t entry, uint64_t stack, uint64_t spsr);

#define SCR_NS (1ul << 0)
#define SCR_IRQ (1ul << 1)
#define SCR_FIQ (1ul << 2)
#define SCR_EA (1ul << 3)
#define SCR_SMD (1ul << 7)
#define SCR_HCE (1ul << 8)
#define SCR_SIF (1ul << 9)
#define SCR_ST (1ul << 11)
#define SCR_TWI (1ul << 12)
// AArch64 at the lower levels, and the bits that are RES1.
#define SCR_BASE 0x430ul

#define HCR_FMO (1ul << 3)
#define HCR_IMO (1ul << 4)
#define HCR_VI (1ul << 7)
#define HCR_TSC (1ul << 19)
#define HCR_RW (1ul << 31)

#define SPSR_EL1 0x3c5ul
#define SPSR_EL2 0x3c9ul

static volatile int interrupts;
static uint64_t resume;

// Acknowledges the interrupts of Group 0 at EL3, and reports the group of one
// that belongs to another.
static void handle_fast(void) {
  uint64_t pending = READ(ICC_HPPIR0_EL1), intid = READ(ICC_IAR0_EL1);
  show("  monitor pending", pending);
  show("  monitor interrupt", intid);
  if (intid < 1020) {
    show("  running priority", READ(ICC_RPR_EL1));
    WRITE(CNTPS_CTL_EL1, 0);
    WRITE(ICC_EOIR0_EL1, intid);
  } else {
    // The interrupt is one of a Group 1.
    intid = READ(ICC_IAR1_EL1);
    show("  monitor group 1", intid);
    WRITE(ICC_EOIR1_EL1, intid);
  }
  ++interrupts;
}

// Reports an exception and returns whether it is a call.
static int report(const char *level, uint64_t vector, uint64_t esr,
                  uint64_t far) {
  uint64_t class = esr >> 26 & 63;
  print(level);
  show(" vector", vector);
  // The compiler chooses the register of an access to a System register.
  show("  syndrome", class == 0x18 ? esr & ~(31ul << 5) : esr);
  if (class == 0x20 || class == 0x21 || class == 0x24 || class == 0x25)
    show("  address", far & 0xfff);
  return class >= 0x15 && class <= 0x17;
}

// Reports an exception to EL3 and returns the address to resume at.
uint64_t handle_monitor(uint64_t vector, uint64_t *registers) {
  uint64_t pc = READ(elr_el3), esr = READ(esr_el3), class = esr >> 26 & 63;
  (void)registers;
  if (vector % 0x200 == 0x100) {
    show("monitor FIQ from", READ(spsr_el3) & 0xf);
    handle_fast();
    return pc;
  }
  if (vector % 0x200 == 0x80) {
    show("monitor IRQ from", READ(spsr_el3) & 0xf);
    uint64_t intid = READ(ICC_IAR1_EL1);
    show("  monitor group 1", intid);
    WRITE(ICC_EOIR1_EL1, intid);
    ++interrupts;
    return pc;
  }
  if (class == 0x17 && vector >= 0x400 && (esr & 0xffff) == 0xff) {
    // The end of the code at a lower level.
    WRITE(spsr_el3, 0x3cd);
    return (uint64_t)run_done;
  }
  int is_call = report("monitor", vector, esr, READ(far_el3));
  if (class == 0x0e) {
    WRITE(spsr_el3, 0x3cd);
    return (uint64_t)run_done;
  }
  // A fetch that faults returns to its caller.
  if (class == 0x20 || class == 0x21)
    return resume;
  return is_call ? pc : pc + 4;
}

uint64_t handle_el2(uint64_t vector, uint64_t *registers) {
  uint64_t pc = READ(elr_el2), esr = READ(esr_el2);
  (void)registers;
  if (vector % 0x200 == 0x80) {
    uint64_t intid = READ(ICC_IAR1_EL1);
    show("EL2 interrupt", intid);
    WRITE(ICC_EOIR1_EL1, intid);
    ++interrupts;
    return pc;
  }
  int is_call = report("EL2", vector, esr, READ(far_el2));
  // A trapped SMC has the address of the instruction.
  return is_call && esr >> 26 != 0x17 ? pc : pc + 4;
}

uint64_t handle_el1(uint64_t vector, uint64_t *registers) {
  uint64_t pc = READ(elr_el1), esr = READ(esr_el1), class = esr >> 26 & 63;
  (void)registers;
  if (vector % 0x200 == 0x80 || vector % 0x200 == 0x100) {
    int fast = vector % 0x200 == 0x100;
    uint64_t intid = fast ? READ(ICC_IAR0_EL1) : READ(ICC_IAR1_EL1);
    show(fast ? "EL1 fast interrupt" : "EL1 interrupt", intid);
    show("  running priority", READ(ICC_RPR_EL1));
    if (intid == 29)
      WRITE(CNTPS_CTL_EL1, 0);
    if (fast)
      WRITE(ICC_EOIR0_EL1, intid);
    else
      WRITE(ICC_EOIR1_EL1, intid);
    ++interrupts;
    return pc;
  }
  int is_call = report("EL1", vector, esr, READ(far_el1));
  if (class == 0x20 || class == 0x21)
    return resume;
  return is_call ? pc : pc + 4;
}

static void run_at(uint64_t scr, uint64_t spsr, void (*entry)(void)) {
  WRITE(scr_el3, SCR_BASE | scr);
  register uint64_t x0 __asm__("x0") = (uint64_t)entry;
  register uint64_t x1 __asm__("x1") = (uint64_t)lower_stack_top;
  register uint64_t x2 __asm__("x2") = spsr;
  __asm__ volatile("bl run"
                   : "+r"(x0), "+r"(x1), "+r"(x2)
                   :
                   : "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11",
                     "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x30",
                     "memory", "cc");
  WRITE(scr_el3, SCR_BASE);
}

#define END() __asm__ volatile("smc #0xff" ::: "memory")

// The syndrome of an access may have the number of its register.
static uint64_t load(uint64_t address) {
  register uint64_t value __asm__("x8") = 0;
  __asm__ volatile("ldr %w0, [%1]" : "+r"(value) : "r"(address) : "memory");
  return value;
}

static void store(uint64_t address, uint32_t data) {
  register uint64_t value __asm__("x8") = data;
  __asm__ volatile("str %w0, [%1]" ::"r"(value), "r"(address) : "memory");
}

// Calls code that may fault, which continues after the call.
static void call(uint64_t address) {
  __asm__ volatile("adr x9, 1f\n\t"
                   "str x9, %1\n\t"
                   "blr %0\n"
                   "1:"
                   :
                   : "r"(address), "m"(resume)
                   : "x9", "x30", "memory");
}

static void levels(void) {
  show("level", READ(CurrentEL));
  __asm__ volatile("smc #2" ::: "memory");
  show("scr", READ(scr_el3));
  show("secure RAM", load(SECURE_RAM));
  show("secure port", load(SECURE_UART + 0x18));
  show("secure lines", load(SECURE_GPIO + 0x400));
  UNLESS_QEMU(show("secure timer", READ(CNTPS_CTL_EL1));)
  END();
}

static void secure_timer(void) {
  show("secure timer", READ(CNTPS_CTL_EL1));
  END();
}

static void call_el2(void) {
  __asm__ volatile("hvc #1" ::: "memory");
  END();
}

static void exceptions(void) {
  print("exceptions\n");
  show("Non-secure", READ(scr_el3) & SCR_NS);
  // The line that powers the machine off is an input.
  store(SECURE_GPIO + 4, 1);
  show("level", READ(CurrentEL));
  show("EL3", (READ(id_aa64pfr0_el1) >> 12 & 0xf) != 0);
  __asm__ volatile("smc #3" ::: "memory");
  __asm__ volatile("svc #4" ::: "memory");
  __asm__ volatile("hvc #5" ::: "memory");
  WRITE(scr_el3, SCR_BASE | SCR_HCE);
  __asm__ volatile("hvc #6" ::: "memory");
  WRITE(scr_el3, SCR_BASE | SCR_SMD);
  __asm__ volatile("smc #7" ::: "memory");
  WRITE(scr_el3, SCR_BASE);
  store(SECURE_RAM, 0x5ec);
  show("secure RAM", load(SECURE_RAM));
  show("secure port", load(SECURE_UART + 0x18));
  print("Non-secure EL2\n");
  run_at(SCR_NS | SCR_HCE, SPSR_EL2, levels);
  print("Non-secure EL1\n");
  run_at(SCR_NS | SCR_HCE, SPSR_EL1, levels);
  print("Secure EL1\n");
  run_at(SCR_HCE, SPSR_EL1, levels);
  run_at(0, SPSR_EL1, secure_timer);
  run_at(SCR_ST, SPSR_EL1, secure_timer);
  print("calls of EL2\n");
  run_at(SCR_NS | SCR_HCE, SPSR_EL1, call_el2);
  run_at(SCR_NS, SPSR_EL1, call_el2);
  // The Secure state has no EL2, and SCR_EL3.EA routes external aborts.
  UNLESS_QEMU(run_at(SCR_HCE, SPSR_EL1, call_el2); print("routed aborts\n");
              run_at(SCR_NS | SCR_EA, SPSR_EL1, levels);)
}

static void sleep(void) {
  __asm__ volatile("wfi");
  WRITE(cpacr_el1, 3ul << 20);
  __asm__ volatile("smc #8" ::: "memory");
  END();
}

static void call_monitor(void) {
  __asm__ volatile("smc #9" ::: "memory");
  END();
}

static void enter_illegal(void) { END(); }

static void traps(void) {
  print("traps\n");
  WRITE(cptr_el3, 1ul << 31);
  WRITE(hcr_el2, HCR_RW);
  run_at(SCR_NS | SCR_TWI, SPSR_EL1, sleep);
  WRITE(cptr_el3, 0);
  // EL2 traps the SMC of the Non-secure EL1 only.
  WRITE(hcr_el2, HCR_RW | HCR_TSC);
  print("trapped SMC\n");
  run_at(0, SPSR_EL1, call_monitor);
  WRITE(hcr_el2, HCR_RW);
  // The Secure state has no EL2.
  print("return to Secure EL2\n");
  run_at(0, SPSR_EL2, enter_illegal);
}

#define TABLE_OF(name) static uint64_t name[512] __attribute__((aligned(4096)))
TABLE_OF(table);
TABLE_OF(middle);
TABLE_OF(window);
TABLE_OF(other_table);
static uint64_t frames[3][512] __attribute__((aligned(4096)));

#define VALID 1ul
#define TABLE 3ul
#define PAGE_DESC 3ul
#define NONSECURE (1ul << 5)
#define READ_ONLY (1ul << 7)
#define NORMAL (1ul << 10 | 3ul << 8)
#define DEVICE (1ul << 10 | 1ul << 2)
#define XN (1ul << 54)

#define WINDOW 0x80000000ul

static void map(unsigned page, uint64_t descriptor) {
  window[page] = descriptor;
  __asm__ volatile("dsb ishst\n\ttlbi vae3is, %0\n\ttlbi alle1is\n\tdsb ish\n\t"
                   "isb" ::"r"((WINDOW + page * PAGE) >> 12));
}

// The translation controls with input addresses of a number of bits, output
// addresses of a size, and the walks of the second half disabled.
#define TCR(bits, size)                                                        \
  ((64ul - (bits)) | 1ul << 8 | 1ul << 10 | 3ul << 12 | (size) << 16 |         \
   1ul << 23 | 1ul << 31)
#define TCR1(bits, size)                                                       \
  ((64ul - (bits)) | 1ul << 8 | 1ul << 10 | 3ul << 12 | 1ul << 23 |            \
   (size) << 32)

static void probe(uint64_t address) {
  __asm__ volatile("at s1e3r, %0\n\tisb" ::"r"(address));
  uint64_t par = READ(par_el1);
  // A successful translation, with its address space, or the status of a fault.
  show("  translation", par & 1 ? par & 0x7f : par & 0x200);
}

static void use_window(void) {
  show("load", load(WINDOW));
  store(WINDOW, 0x11);
  show("secure page", load(WINDOW + PAGE));
  show("nonsecure alias", load(WINDOW + 2 * PAGE));
  store(WINDOW + 3 * PAGE, 1);
  call(WINDOW + 4 * PAGE);
  call(WINDOW + 5 * PAGE);
  show("missing", load(WINDOW + 6 * PAGE));
  show("outside", load(1ul << 40));
}

static void use_window_lower(void) {
  use_window();
  END();
}

static void translation(void) {
  print("translation\n");
  middle[0] = (uint64_t)window | TABLE;
  // Level 1, with blocks of 1 GiB for the devices and the RAM.
  table[0] = DEVICE | VALID;
  table[1] = 0x40000000 | NORMAL | VALID;
  table[2] = (uint64_t)middle | TABLE;
  frames[0][0] = 0x123;
  frames[1][0] = 0xd65f03c0;
  store(SECURE_RAM + PAGE, 0x5ec2);
  WRITE(mair_el3, 0x00ff);
  WRITE(mair_el1, 0x00ff);
  WRITE(ttbr0_el3, table);
  WRITE(ttbr0_el1, table);
  map(0, (uint64_t)frames[0] | NORMAL | PAGE_DESC);
  map(1, (SECURE_RAM + PAGE) | NORMAL | PAGE_DESC);
  map(2, (SECURE_RAM + PAGE) | NORMAL | NONSECURE | PAGE_DESC);
  map(3, (uint64_t)frames[0] | NORMAL | READ_ONLY | PAGE_DESC);
  map(4, (uint64_t)frames[1] | NORMAL | READ_ONLY | PAGE_DESC);
  map(5, (uint64_t)frames[1] | NORMAL | READ_ONLY | XN | PAGE_DESC);
  map(6, 0);
  uint64_t sctlr = READ(sctlr_el3);
  WRITE(tcr_el3, TCR(32, 0));
  __asm__ volatile("dsb sy\n\ttlbi alle3\n\tdsb sy\n\tisb");
  WRITE(sctlr_el3, sctlr | 1);
  use_window();
  for (unsigned i = 0; i < 7; ++i)
    probe(WINDOW + i * PAGE);
  // Fetches of Non-secure memory in the Secure state.
  print("no Non-secure fetches\n");
  map(4, (uint64_t)frames[1] | NORMAL | NONSECURE | READ_ONLY | PAGE_DESC);
  call(WINDOW + 4 * PAGE);
  WRITE(scr_el3, SCR_BASE | SCR_SIF);
  __asm__ volatile("tlbi alle3\n\tdsb sy\n\tisb");
  call(WINDOW + 4 * PAGE);
  WRITE(scr_el3, SCR_BASE);
  // An output address beyond the size of 32 bits, and with 36 bits.
  print("address sizes\n");
  map(6, 1ul << 32 | NORMAL | PAGE_DESC);
  probe(WINDOW + 6 * PAGE);
  WRITE(tcr_el3, TCR(32, 1ul));
  __asm__ volatile("tlbi alle3\n\tdsb sy\n\tisb");
  probe(WINDOW + 6 * PAGE);
  // Input addresses of 36 bits, and of 30 bits, whose first table is at
  // level 2.
  WRITE(tcr_el3, TCR(36, 1ul));
  __asm__ volatile("tlbi alle3\n\tdsb sy\n\tisb");
  probe(WINDOW);
  probe(1ul << 32);
  probe(1ul << 36);
  WRITE(sctlr_el3, sctlr);
  WRITE(tcr_el3, TCR(48, 5ul));
  other_table[0] = (uint64_t)table | TABLE;
  WRITE(ttbr0_el3, other_table);
  __asm__ volatile("tlbi alle3\n\tdsb sy\n\tisb");
  WRITE(sctlr_el3, sctlr | 1);
  probe(WINDOW);
  probe(1ul << 39);
  probe(1ul << 48);
  WRITE(sctlr_el3, sctlr);
  __asm__ volatile("tlbi alle3\n\tdsb sy\n\tisb");

  // The same tables in the two states of EL1. The bit of the address space has
  // no effect in the Non-secure one.
  map(4, (uint64_t)frames[1] | NORMAL | READ_ONLY | PAGE_DESC);
  map(6, 0);
  uint64_t sctlr1 = READ(sctlr_el1);
  WRITE(tcr_el1, TCR1(32, 0ul));
  WRITE(sctlr_el1, sctlr1 | 1);
  print("Secure EL1\n");
  run_at(0, SPSR_EL1, use_window_lower);
  print("Non-secure EL1\n");
  run_at(SCR_NS, SPSR_EL1, use_window_lower);
  WRITE(sctlr_el1, sctlr1);
}

// Generates an SGI for the processor.
#define SGI(intid) ((uint64_t)(intid) << 24 | 1)

// Reports the interrupt that is pending for the monitor, and takes it.
static void take(const char *name, uint64_t route) {
  print(name);
  put('\n');
  WRITE(scr_el3, SCR_BASE | route);
  __asm__ volatile("msr daifclr, #3\n\tisb\n\tnop\n\tmsr daifset, #3");
  WRITE(scr_el3, SCR_BASE);
}

static void interrupted(void) {
  show("status", READ(isr_el1));
  int before = interrupts;
  __asm__ volatile("msr daifclr, #3\n\tisb\n\tnop\n\tmsr daifset, #3");
  show("taken", (uint64_t)(interrupts - before));
  show("pending", READ(ICC_HPPIR1_EL1));
  show("pending group 0", READ(ICC_HPPIR0_EL1));
  END();
}

// Reads the interrupt controller as the Non-secure state sees it.
static void view(void) {
  show("mask", READ(ICC_PMR_EL1));
  WRITE(ICC_PMR_EL1, 0x80);
  show("mask", READ(ICC_PMR_EL1));
  WRITE(ICC_PMR_EL1, 0xf0);
  show("enable", READ(ICC_IGRPEN1_EL1));
  show("control", *reg32(GICD) & 0x7f);
  *reg32(GICD) = 0;
  show("control", *reg32(GICD) & 0x7f);
  UNLESS_QEMU(*reg32(GICR + 0x14) = 2; show("sleep", *reg32(GICR + 0x14));)
  show("two states", *reg32(GICD + 4) >> 10 & 1);
  volatile uint32_t *sgis = reg32(GICR + 0x10000);
  show("groups", sgis[0x80 / 4]);
  show("group modifiers", sgis[0xd00 / 4]);
  show("enabled", sgis[0x100 / 4]);
  show("pending", sgis[0x200 / 4] & 0xffff);
  show("priorities", sgis[0x400 / 4]);
  sgis[0x400 / 4] = 0x40404040;
  sgis[0x180 / 4] = 0xffff;
  sgis[0x80 / 4] = 0;
  show("priorities", sgis[0x400 / 4]);
  show("enabled", sgis[0x100 / 4]);
  sgis[0x100 / 4] = 0xffff;
  // The SGIs of the other groups are not for the Non-secure state.
  WRITE(ICC_SGI0R_EL1, SGI(1));
  WRITE(ICC_ASGI1R_EL1, SGI(2));
  WRITE(ICC_SGI1R_EL1, SGI(3));
  END();
}

// Looks for the pending interrupts without taking them.
static void look(void) {
  show("pending", READ(ICC_HPPIR1_EL1));
  show("pending group 0", READ(ICC_HPPIR0_EL1));
  show("acknowledged", READ(ICC_IAR0_EL1));
  END();
}

// Ends and deactivates the interrupts of the Secure groups, and writes the
// controls that the Non-secure state only reads.
static void interfere(void) {
  WRITE(ICC_EOIR0_EL1, 1);
  WRITE(ICC_CTLR_EL1, 0x43);
  show("control", READ(ICC_CTLR_EL1) & 0x43);
  WRITE(ICC_DIR_EL1, 1);
  WRITE(ICC_DIR_EL1, 2);
  // The priority of SGI 4 alone.
  *(volatile uint8_t *)(GICR + 0x10404) = 0x40;
  END();
}

// Deactivates an interrupt of each group.
static void deactivate(void) {
  for (uint64_t intid = 1; intid <= 3; ++intid)
    WRITE(ICC_DIR_EL1, intid);
  END();
}

static void binary_point(void) {
  WRITE(ICC_BPR1_EL1, 0);
  show("binary point", READ(ICC_BPR1_EL1));
  WRITE(ICC_BPR1_EL1, 7);
  show("binary point", READ(ICC_BPR1_EL1));
  END();
}

// Uses the registers of the interrupts of one state while SCR_EL3 selects the
// other, and lets the Non-secure state access those of the Secure state.
static void cross_states(void) {
  print("states\n");
  volatile uint32_t *sgis = reg32(GICR + 0x10000);
  WRITE(ICC_SGI1R_EL1, SGI(1));
  show("SGI of group 0", sgis[0x200 / 4]);
  sgis[0x280 / 4] = 0xe;
  for (uint64_t state = 0; state <= SCR_NS; ++state) {
    WRITE(scr_el3, SCR_BASE | state);
    WRITE(ICC_SGI1R_EL1, SGI(2));
    WRITE(ICC_ASGI1R_EL1, SGI(3));
    show("SGIs", sgis[0x200 / 4]);
    for (int i = 0; i < 2; ++i) {
      show("pending", READ(ICC_HPPIR1_EL1));
      uint64_t intid = READ(ICC_IAR1_EL1);
      show("acknowledged", intid);
      WRITE(ICC_EOIR1_EL1, intid);
      show("running priority", READ(ICC_RPR_EL1));
    }
  }
  WRITE(scr_el3, SCR_BASE);

  uint32_t groups = sgis[0x80 / 4];
  sgis[0x80 / 4] = groups | 0xf0;
  sgis[0x404 / 4] = 0x60504020;
  WRITE(ICC_CTLR_EL3, 1ul << 2);
  WRITE(ICC_SGI1R_EL1, SGI(2));
  WRITE(ICC_EOIR1_EL1, READ(ICC_IAR1_EL1));
  WRITE(ICC_SGI0R_EL1, SGI(1));
  show("acknowledged", READ(ICC_IAR0_EL1));
  run_at(SCR_NS, SPSR_EL1, interfere);
  show("active", sgis[0x300 / 4]);
  show("running priority", READ(ICC_RPR_EL1));
  show("control", READ(ICC_CTLR_EL3) & 0x53);
  show("priorities", sgis[0x404 / 4]);
  WRITE(ICC_EOIR0_EL1, 1);
  // A level below EL3 does not deactivate the interrupts that EL3 takes. EL1
  // has an EOImode in each state.
  WRITE(ICC_CTLR_EL3, 7ul << 2);
  static const uint16_t routes[] = {0,      SCR_FIQ,          SCR_IRQ,
                                    SCR_NS, SCR_NS | SCR_FIQ, SCR_NS | SCR_IRQ};
  for (int i = 0; i < 6; ++i) {
    sgis[0x300 / 4] = 0xe;
    run_at(routes[i], SPSR_EL1, deactivate);
    show("active", sgis[0x300 / 4]);
  }
  sgis[0x380 / 4] = 0xe;
  sgis[0x80 / 4] = groups;
  // The priorities of interrupts that do not exist.
  show("no priority", *(volatile uint8_t *)(GICD + 0x440));
  WRITE(ICC_CTLR_EL3, 0);

  print("binary points\n");
  WRITE(ICC_BPR0_EL1, 0);
  WRITE(ICC_BPR1_EL1, 0);
  show("binary point 0", READ(ICC_BPR0_EL1));
  show("binary point", READ(ICC_BPR1_EL1));
  run_at(0, SPSR_EL1, binary_point);
  run_at(SCR_NS, SPSR_EL1, binary_point);
  WRITE(ICC_BPR0_EL1, 3);
  WRITE(ICC_CTLR_EL3, 3);
  run_at(SCR_NS, SPSR_EL1, binary_point);
  run_at(0, SPSR_EL1, binary_point);
  show("binary point 0", READ(ICC_BPR0_EL1));
  WRITE(ICC_CTLR_EL3, 0);
  // SGI 1 has a higher priority than SGI 2, but only preempts it when both
  // binary points tell them apart.
  static const uint8_t points[][2] = {{3, 2}, {5, 2}, {2, 5}};
  for (int i = 0; i < 3; ++i) {
    WRITE(ICC_BPR0_EL1, points[i][0]);
    WRITE(ICC_BPR1_EL1, points[i][1]);
    WRITE(ICC_SGI1R_EL1, SGI(2));
    show("acknowledged", READ(ICC_IAR1_EL1));
    show("running priority", READ(ICC_RPR_EL1));
    WRITE(ICC_SGI0R_EL1, SGI(1));
    uint64_t intid = READ(ICC_IAR0_EL1);
    show("preempting", intid);
    WRITE(ICC_EOIR0_EL1, intid);
    WRITE(ICC_EOIR1_EL1, 2);
    sgis[0x280 / 4] = 0xe;
  }
  WRITE(scr_el3, SCR_BASE | SCR_NS);
  for (uint64_t point = 5; point <= 6; ++point) {
    WRITE(ICC_BPR1_EL1, point);
    WRITE(ICC_ASGI1R_EL1, SGI(3));
    show("acknowledged", READ(ICC_IAR1_EL1));
    show("running priority", READ(ICC_RPR_EL1));
    WRITE(ICC_EOIR1_EL1, 3);
  }
  WRITE(ICC_BPR1_EL1, 0);
  WRITE(scr_el3, SCR_BASE);
  // The binary point of Group 0 for every group.
  WRITE(ICC_BPR1_EL1, 0);
  WRITE(ICC_BPR0_EL1, 5);
  WRITE(ICC_CTLR_EL3, 3);
  WRITE(ICC_SGI1R_EL1, SGI(2));
  show("acknowledged", READ(ICC_IAR1_EL1));
  show("running priority", READ(ICC_RPR_EL1));
  WRITE(ICC_EOIR1_EL1, 2);
  WRITE(ICC_ASGI1R_EL1, SGI(3));
  show("acknowledged", READ(ICC_IAR1_EL1));
  show("running priority", READ(ICC_RPR_EL1));
  WRITE(ICC_EOIR1_EL1, 3);
  WRITE(ICC_CTLR_EL3, 0);
  WRITE(ICC_BPR0_EL1, 0);
  WRITE(ICC_BPR1_EL1, 0);
  WRITE(scr_el3, SCR_BASE | SCR_NS);
  WRITE(ICC_BPR1_EL1, 0);
  WRITE(scr_el3, SCR_BASE);
}

static void timer_interrupt(void) {
  WRITE(CNTPS_CVAL_EL1, READ(cntpct_el0) + 100);
  WRITE(CNTPS_CTL_EL1, 1);
  while (!(READ(CNTPS_CTL_EL1) & 4))
    continue;
  interrupted();
}

static void interrupt_groups(void) {
  print("interrupts\n");
  volatile uint32_t *sgis = reg32(GICR + 0x10000);
  *reg32(GICR + 0x14) = 0;
  while (*reg32(GICR + 0x14) & 4)
    continue;
  // SGI 1 in Group 0, SGI 2 and the secure timer in the Secure Group 1, and
  // SGI 3 in the Non-secure one.
  *reg32(GICD) = 0x30;
  *reg32(GICD) = 0x37;
  show("control", *reg32(GICD) & 0x7f);
  sgis[0x80 / 4] = 1u << 3;
  sgis[0xd00 / 4] = 1u << 2 | 1u << 29;
  sgis[0x400 / 4] = 0xa0302000;
  sgis[0x41c / 4] = 0x00003000;
  sgis[0x100 / 4] = 0xe | 1u << 29;
  show("groups", sgis[0x80 / 4]);
  show("group modifiers", sgis[0xd00 / 4]);
  WRITE(ICC_SRE_EL3, 0xf);
  WRITE(ICC_PMR_EL1, 0xf8);
  WRITE(ICC_IGRPEN0_EL1, 1);
  // The enables of both states, which EL1 sees in its own register.
  WRITE(ICC_IGRPEN1_EL3, 3);
  show("enable", READ(ICC_IGRPEN1_EL1));
  WRITE(ICC_IGRPEN1_EL1, 0);
  show("enables", READ(ICC_IGRPEN1_EL3));
  WRITE(ICC_IGRPEN1_EL3, 3);
  WRITE(ICC_CTLR_EL3, 1ul << 4);
  show("control", READ(ICC_CTLR_EL1) & 3);
  WRITE(scr_el3, SCR_BASE | SCR_NS);
  show("control", READ(ICC_CTLR_EL1) & 3);
  WRITE(ICC_SRE_EL2, 0xf);
  WRITE(ICC_CTLR_EL3, 0);
  WRITE(scr_el3, SCR_BASE);

  // Each group, routed to EL3.
  WRITE(ICC_SGI0R_EL1, SGI(1));
  take("group 0 not routed", 0);
  WRITE(hcr_el2, HCR_RW | HCR_FMO);
  take("group 0 routed to EL2", SCR_NS);
  WRITE(hcr_el2, HCR_RW);
  take("group 0", SCR_FIQ);
  WRITE(ICC_SGI1R_EL1, SGI(2));
  take("secure group 1 as IRQ", SCR_IRQ);
  take("secure group 1", SCR_FIQ);
  WRITE(ICC_ASGI1R_EL1, SGI(3));
  take("nonsecure group 1", SCR_FIQ);
  // The enables of the two Groups 1 are independent.
  WRITE(ICC_IGRPEN1_EL3, 1);
  WRITE(ICC_SGI1R_EL1, SGI(2));
  take("secure group 1 disabled", SCR_FIQ);
  WRITE(ICC_IGRPEN1_EL3, 2);
  take("secure group 1 enabled", SCR_FIQ);
  WRITE(ICC_ASGI1R_EL1, SGI(3));
  take("nonsecure group 1 disabled", SCR_FIQ);
  WRITE(ICC_IGRPEN1_EL3, 3);
  take("nonsecure group 1 enabled", SCR_FIQ);

  // The end of an interrupt in the register of another group has no effect, and
  // EL3 has its own control of the deactivation.
  print("ends\n");
  WRITE(ICC_SGI0R_EL1, SGI(1));
  show("acknowledged", READ(ICC_IAR0_EL1));
  WRITE(ICC_EOIR1_EL1, 1);
  show("running priority", READ(ICC_RPR_EL1));
  WRITE(ICC_CTLR_EL3, 1ul << 2);
  WRITE(ICC_EOIR0_EL1, 1);
  show("running priority", READ(ICC_RPR_EL1));
  show("active", sgis[0x300 / 4]);
  WRITE(ICC_DIR_EL1, 1);
  show("active", sgis[0x300 / 4]);
  WRITE(ICC_CTLR_EL3, 0);
  cross_states();

  static const struct {
    const char *name;
    uint64_t scr;
  } states[] = {{"Secure EL1", 0},
                {"Secure EL1 with routed FIQ", SCR_FIQ},
                {"Non-secure EL1", SCR_NS},
                {"Non-secure EL1 with routed FIQ", SCR_NS | SCR_FIQ}};
  for (unsigned i = 0; i < 4; ++i)
    for (unsigned intid = 1; intid <= 3; ++intid) {
      // EL1 cannot acknowledge an interrupt that its state does not see, which
      // it would take again and again.
      if ((i == 0 && intid == 3) || (i == 2 && intid != 3))
        continue;
      print(states[i].name);
      show(" SGI", intid);
      if (intid == 1)
        WRITE(ICC_SGI0R_EL1, SGI(1));
      else if (intid == 2)
        WRITE(ICC_SGI1R_EL1, SGI(2));
      else
        WRITE(ICC_ASGI1R_EL1, SGI(3));
      run_at(states[i].scr, SPSR_EL1, interrupted);
      // Removes an interrupt that the code did not take.
      sgis[0x280 / 4] = 0xe;
    }
  // The Non-secure state does not see the interrupts of the Secure groups.
  print("Non-secure EL1 with SGI 1\n");
  WRITE(ICC_SGI0R_EL1, SGI(1));
  run_at(SCR_NS, SPSR_EL1, look);
  sgis[0x280 / 4] = 0xe;
  // The controls of EL2 have no effect in the Secure state.
  print("Secure EL1 with interrupts for EL2\n");
  WRITE(hcr_el2, HCR_RW | HCR_IMO | HCR_VI);
  run_at(0, SPSR_EL1, interrupted);
  WRITE(ICC_SGI1R_EL1, SGI(2));
  run_at(0, SPSR_EL1, interrupted);
  WRITE(hcr_el2, HCR_RW);
  print("secure timer\n");
  run_at(SCR_ST, SPSR_EL1, timer_interrupt);
  WRITE(CNTPS_CTL_EL1, 0);

  print("Non-secure view\n");
  run_at(SCR_NS | SCR_FIQ, SPSR_EL1, view);
  show("mask", READ(ICC_PMR_EL1));
  show("control", *reg32(GICD) & 0x7f);
  show("sleep", *reg32(GICR + 0x14));
  show("priorities", sgis[0x400 / 4]);
  show("pending", sgis[0x200 / 4]);
  sgis[0x280 / 4] = 0xe;
}

void main(void) {
  WRITE(hcr_el2, HCR_RW);
  WRITE(cptr_el2, 0x33ff);
  WRITE(sctlr_el2, 0x30c50830);
  WRITE(sctlr_el1, 0x30d00800);
  exceptions();
  traps();
  translation();
  interrupt_groups();
  print("done\n");
}
