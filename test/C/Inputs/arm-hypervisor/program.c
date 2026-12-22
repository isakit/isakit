// A hypervisor for the system runtime, which prints what it and its guest
// observe of the second stage of translation, traps, virtual interrupts, and
// timers. It also runs on the virt machine of QEMU with EL2 and a GICv3.

typedef unsigned char uint8_t;
typedef unsigned int uint32_t;
typedef unsigned long uint64_t;

#define UART 0x09000000ul
#define GICD 0x08000000ul
#define GICR 0x080a0000ul
#define PAGE 4096ul

#define READ(reg)                                                              \
  ({                                                                           \
    uint64_t value;                                                            \
    __asm__ volatile("mrs %0, " #reg : "=r"(value));                           \
    value;                                                                     \
  })
#define WRITE(reg, value)                                                      \
  __asm__ volatile("msr " #reg ", %0\n\tisb" ::"r"((uint64_t)(value)))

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
  for (int shift = 60; shift >= 0; shift -= 4)
    put("0123456789abcdef"[value >> shift & 15]);
  put('\n');
}

extern char guest_stack_top[], run_done[], user_code[];
void run(uint64_t entry, uint64_t stack, uint64_t spsr);

// The tables of the second stage, of EL2, and of the guest.
#define TABLE_OF(name) static uint64_t name[512] __attribute__((aligned(4096)))
TABLE_OF(stage2);
TABLE_OF(stage2_middle);
TABLE_OF(stage2_window);
TABLE_OF(host_table);
TABLE_OF(host_middle);
TABLE_OF(host_window);
TABLE_OF(guest_table);
static uint64_t frames[4][512] __attribute__((aligned(4096)));

#define VALID 1ul
#define TABLE 3ul
#define PAGE_DESC 3ul
#define ACCESSED (1ul << 10)
#define SHARED (3ul << 8)
#define NORMAL (ACCESSED | SHARED)
#define DEVICE (1ul << 2)
#define READ_ONLY (1ul << 7)
#define XN (1ul << 54)

// The attributes of the second stage.
#define S2_NORMAL (15ul << 2 | NORMAL)
#define S2_DEVICE (1ul << 2 | NORMAL)
#define S2_READ (1ul << 6)
#define S2_WRITE (1ul << 7)
#define S2_ALL (S2_READ | S2_WRITE)

// The pages of the tests, as intermediate physical addresses and as virtual
// addresses of EL2.
#define WINDOW 0x80000000ul

#define HCR_VM (1ul << 0)
#define HCR_FMO (1ul << 3)
#define HCR_IMO (1ul << 4)
#define HCR_AMO (1ul << 5)
#define HCR_VF (1ul << 6)
#define HCR_VI (1ul << 7)
#define HCR_VSE (1ul << 8)
#define HCR_TWI (1ul << 13)
#define HCR_TID3 (1ul << 18)
#define HCR_TSC (1ul << 19)
#define HCR_TVM (1ul << 26)
#define HCR_TGE (1ul << 27)
#define HCR_RW (1ul << 31)
#define HCR_GUEST (HCR_RW | HCR_VM | HCR_FMO | HCR_IMO | HCR_AMO)

static volatile int physical_interrupts, forward_timer;

static void handle_physical(void) {
  uint64_t intid = READ(ICC_IAR1_EL1);
  show("physical interrupt", intid);
  if (intid == 25) {
    show("maintenance", READ(ich_misr_el2));
    show("ended", READ(ich_eisr_el2));
    show("empty", READ(ich_elrsr_el2) & 15);
    // The guest continues without the reasons.
    WRITE(ich_hcr_el2, 1);
    WRITE(ich_lr1_el2, 0);
  }
  if (intid == 26)
    WRITE(cnthp_ctl_el2, 0);
  WRITE(ICC_EOIR1_EL1, intid);
  if (intid == 27 && forward_timer)
    // The virtual interrupt that ends the physical one.
    WRITE(ich_lr0_el2,
          1ul << 62 | 1ul << 61 | 1ul << 60 | 0x80ul << 48 | 27ul << 32 | 27);
  else if (intid < 1020)
    WRITE(ICC_DIR_EL1, intid);
  ++physical_interrupts;
}

#define LR(group, priority, intid)                                             \
  (1ul << 62 | (uint64_t)(group) << 60 | (uint64_t)(priority) << 48 | (intid))

static void map2(unsigned page, uint64_t descriptor) {
  stage2_window[page] = descriptor;
  __asm__ volatile("dsb ishst\n\t"
                   "tlbi ipas2e1is, %0\n\t"
                   "dsb ish\n\t"
                   "tlbi vmalle1is\n\t"
                   "dsb ish\n\t"
                   "isb" ::"r"((WINDOW + page * PAGE) >> 12));
}

// Serves a call of the guest.
static void serve_guest(uint64_t call) {
  if (call == 0) {
    WRITE(ich_lr0_el2, 0);
  } else if (call == 2) {
    WRITE(hcr_el2, READ(hcr_el2) & ~HCR_VI);
    map2(3, (uint64_t)frames[1] | S2_NORMAL | S2_ALL | PAGE_DESC);
  } else if (call == 3) {
    WRITE(ich_lr2_el2, LR(1, 0x40, 45));
  } else if (call == 4) {
    show("second list", READ(ich_lr1_el2));
  }
}

// Reports an exception to EL2 and returns the address to resume at.
uint64_t handle_host(uint64_t vector, uint64_t *registers) {
  uint64_t pc = READ(elr_el2), esr = READ(esr_el2), class = esr >> 26 & 63;
  if (vector % 0x200 == 0x80) {
    handle_physical();
    return pc;
  }
  if (vector % 0x200 == 0x100) {
    uint64_t intid = READ(ICC_IAR0_EL1);
    show("physical fast interrupt", intid);
    WRITE(cnthp_ctl_el2, 0);
    WRITE(ICC_EOIR0_EL1, intid);
    WRITE(ICC_DIR_EL1, intid);
    ++physical_interrupts;
    return pc;
  }
  show("host vector", vector);
  // The compiler chooses the register of an access to a System register.
  show("syndrome", class == 0x18 ? esr & ~(31ul << 5) : esr);
  if (class == 0x20 || class == 0x21 || class == 0x24 || class == 0x25) {
    show("address", READ(far_el2) & 0xfff);
    // A permission fault does not report the intermediate address, except on a
    // walk of the first stage.
    if (vector >= 0x400 && ((esr & 0x3c) != 0xc || esr & 0x80))
      show("intermediate page", READ(hpfar_el2));
  }
  switch (class) {
  case 0x0e:
    WRITE(spsr_el2, READ(spsr_el2) & ~(1ul << 20));
    return pc;
  case 0x15:
  case 0x16:
    // The end of the guest, or of the code at EL0.
    if (vector >= 0x400 && (esr & 0xffff) >= 5) {
      WRITE(spsr_el2, 0x3c9);
      return (uint64_t)run_done;
    }
    if (vector >= 0x400)
      serve_guest(esr & 0xffff);
    return pc;
  case 0x20:
    // A fetch of the guest returns to its caller.
    return registers[19];
  case 0x21:
    return READ(tpidr_el2);
  case 0x24:
    // The value of an emulated load.
    if (esr >> 24 & 1 && !(esr >> 6 & 1) && (esr >> 16 & 31) < 19)
      registers[esr >> 16 & 31] = 0x5a;
    return pc + 4;
  case 0x18:
    if (esr & 1)
      registers[esr >> 5 & 31] = 0x77;
    return pc + 4;
  case 0x07:
    WRITE(cptr_el2, 0x33ff);
    return pc;
  }
  return pc + 4;
}

// Reports an exception to EL1.
uint64_t handle_guest(uint64_t vector, uint64_t *registers) {
  uint64_t pc = READ(elr_el1);
  (void)registers;
  if (vector % 0x200 == 0x80) {
    uint64_t intid = READ(ICC_IAR1_EL1);
    show("guest interrupt", intid);
    show("guest running priority", READ(ICC_RPR_EL1));
    if (intid == 27)
      WRITE(cntv_ctl_el0, 0);
    if (intid == 1023)
      // The interrupt of HCR_EL2, which the hypervisor removes.
      __asm__ volatile("hvc #2");
    WRITE(ICC_EOIR1_EL1, intid);
    return pc;
  }
  if (vector % 0x200 == 0x100) {
    uint64_t intid = READ(ICC_IAR0_EL1);
    show("guest fast interrupt", intid);
    WRITE(ICC_EOIR0_EL1, intid);
    return pc;
  }
  show("guest vector", vector);
  show("guest syndrome", READ(esr_el1));
  uint64_t class = READ(esr_el1) >> 26;
  return class == 0x15 || vector % 0x200 == 0x180 ? pc : pc + 4;
}

static void map_host(unsigned page, uint64_t descriptor) {
  host_window[page] = descriptor;
  __asm__ volatile("dsb ishst\n\ttlbi vae2is, %0\n\tdsb ish\n\tisb" ::"r"(
      (WINDOW + page * PAGE) >> 12));
}

static void run_guest(void (*entry)(void)) {
  register uint64_t x0 __asm__("x0") = (uint64_t)entry;
  register uint64_t x1 __asm__("x1") = (uint64_t)guest_stack_top;
  register uint64_t x2 __asm__("x2") = 0x3c5;
  __asm__ volatile("bl run"
                   : "+r"(x0), "+r"(x1), "+r"(x2)
                   :
                   : "x3", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11",
                     "x12", "x13", "x14", "x15", "x16", "x17", "x18", "x30",
                     "memory", "cc");
}

#define END_GUEST() __asm__ volatile("hvc #6" ::: "memory")

// The syndrome of a trapped load or store has the number of its register.
static uint64_t load(uint64_t address) {
  register uint64_t value __asm__("x8") = 0;
  __asm__ volatile("ldr %0, [%1]" : "+r"(value) : "r"(address) : "memory");
  return value;
}

static void store(uint64_t address, uint64_t data) {
  register uint64_t value __asm__("x8") = data;
  __asm__ volatile("str %0, [%1]" ::"r"(value), "r"(address) : "memory");
}

static void test_host_exceptions(void) {
  show("level", READ(CurrentEL));
  __asm__ volatile("svc #1");
  __asm__ volatile("hvc #2");
  __asm__ volatile("brk #3");
  __asm__ volatile(".inst 0");
  // A return to EL3, which does not exist.
  __asm__ volatile("adr x9, 1f\n\t"
                   "msr elr_el2, x9\n\t"
                   "mov x9, #0x3cd\n\t"
                   "msr spsr_el2, x9\n\t"
                   "eret\n"
                   "1:" ::
                       : "x9", "memory");
  __asm__ volatile("mrs x0, sctlr_el3" ::: "x0");
}

static void test_host_translation(void) {
  host_table[0] = 0 | DEVICE | NORMAL | VALID | XN;
  host_table[1] = 0x40000000 | NORMAL | VALID;
  host_table[WINDOW >> 30] = (uint64_t)host_middle | TABLE;
  host_middle[0] = (uint64_t)host_window | TABLE;
  WRITE(mair_el2, 0x00ff);
  WRITE(tcr_el2, 0x80853519);
  WRITE(ttbr0_el2, (uint64_t)host_table);
  __asm__ volatile("tlbi alle2\n\tdsb nsh\n\tisb");
  WRITE(sctlr_el2, READ(sctlr_el2) | 0x1005);
  show("host translation", READ(sctlr_el2) & 1);
  frames[0][0] = 0x11;
  frames[1][0] = 0x22;
  load(WINDOW + 8);
  map_host(0, (uint64_t)frames[0] | SHARED | PAGE_DESC | XN);
  load(WINDOW + 16);
  map_host(0, (uint64_t)frames[0] | NORMAL | READ_ONLY | PAGE_DESC | XN);
  show("first", load(WINDOW));
  store(WINDOW + 24, 1);
  __asm__ volatile("adr x9, 1f\n\t"
                   "msr tpidr_el2, x9\n\t"
                   "br %0\n"
                   "1:" ::"r"(WINDOW + 32)
                   : "x9", "memory");
  map_host(0, (uint64_t)frames[1] | NORMAL | PAGE_DESC | XN);
  show("second", load(WINDOW));
  __asm__ volatile("at s1e2r, %0\n\tisb" ::"r"(WINDOW));
  show("translated", (READ(par_el1) & 0xfffffffff000) == (uint64_t)frames[1]);
}

static void enable_stage2(void) {
  stage2[0] = 0 | S2_DEVICE | S2_ALL | VALID;
  stage2[1] = 0x40000000 | S2_NORMAL | S2_ALL | VALID;
  stage2[WINDOW >> 30] = (uint64_t)stage2_middle | TABLE;
  stage2_middle[0] = (uint64_t)stage2_window | TABLE;
  WRITE(vtcr_el2, 0x80053559);
  WRITE(vttbr_el2, 1ul << 48 | (uint64_t)stage2);
  WRITE(hcr_el2, HCR_GUEST);
  WRITE(sctlr_el1, 0x30c50830);
  WRITE(tcr_el1, 0x5b5193519);
  WRITE(vpidr_el2, 0x410fd000);
  WRITE(vmpidr_el2, 0x80000042);
  __asm__ volatile("tlbi vmalls12e1\n\tdsb nsh\n\tisb");
}

static void guest_basics(void) {
  show("guest level", READ(CurrentEL));
  show("identification", READ(midr_el1));
  show("affinity", READ(mpidr_el1));
  __asm__ volatile("svc #1");
  __asm__ volatile("hvc #1");
  // A register of EL2, which is UNDEFINED.
  __asm__ volatile("mrs x0, hcr_el2" ::: "x0");
  END_GUEST();
}

static void guest_faults(void) {
  // Pages without a translation, without the access flag, and read-only.
  load(WINDOW + 8);
  load(WINDOW + PAGE + 16);
  show("read-only", load(WINDOW + 2 * PAGE));
  store(WINDOW + 2 * PAGE + 24, 1);
  __asm__ volatile("mov x19, x30\n\t"
                   "blr %0" ::"r"(WINDOW + 32)
                   : "x19", "x30", "memory");
  END_GUEST();
}

// The loads and stores whose syndrome describes the access, and some whose
// syndrome does not.
static void guest_emulation(void) {
  register uint64_t value __asm__("x8");
  register uint64_t address __asm__("x9") = WINDOW + 0x100;
  uint64_t other;
#define EMULATE(text)                                                          \
  value = 0;                                                                   \
  __asm__ volatile(text : "+r"(value), "+r"(address)::"memory")
  EMULATE("ldrb %w0, [%1, #1]");
  uint64_t emulated = value;
  EMULATE("ldrh %w0, [%1, #2]");
  EMULATE("ldr %w0, [%1, #4]");
  EMULATE("ldr %x0, [%1, #8]");
  EMULATE("ldrsb %w0, [%1]");
  EMULATE("ldrsb %x0, [%1]");
  EMULATE("ldrsh %x0, [%1]");
  EMULATE("ldrsw %x0, [%1]");
  EMULATE("ldur %w0, [%1, #-4]");
  EMULATE("ldtr %x0, [%1]");
  EMULATE("ldr %x0, [%1, xzr]");
  EMULATE("ldar %w0, [%1]");
  EMULATE("ldarb %w0, [%1]");
  EMULATE("strb %w0, [%1]");
  EMULATE("str %w0, [%1]");
  EMULATE("str %x0, [%1]");
  EMULATE("str xzr, [%1]");
  EMULATE("stlr %x0, [%1]");
  EMULATE("sttrh %w0, [%1]");
  __asm__ volatile("ldp %0, %1, [%2]"
                   : "=&r"(value), "=&r"(other)
                   : "r"(address)
                   : "memory");
  EMULATE("ldxr %x0, [%1]");
  EMULATE("ldr %x0, [%1], #0");
  EMULATE("str %x0, [%1, #0]!");
  // Loads of literals on the next page.
  __asm__ volatile("mov x19, x30\n\t"
                   "blr %0" ::"r"(WINDOW + 6 * PAGE)
                   : "x8", "x19", "x30", "memory");
  show("emulated", emulated);
  END_GUEST();
}

static void guest_translation(void) {
  guest_table[0] = 0 | DEVICE | NORMAL | VALID | XN;
  guest_table[1] = 0x40000000 | NORMAL | VALID;
  guest_table[2] = WINDOW | NORMAL | VALID;
  // A table whose page has no second stage translation.
  guest_table[4] = (WINDOW + 5 * PAGE) | TABLE;
  WRITE(mair_el1, 0x00ff);
  // The upper half has no walks, so its other controls have no effect.
  WRITE(tcr_el1, 0x500803519);
  WRITE(ttbr0_el1, (uint64_t)guest_table);
  WRITE(sctlr_el1, READ(sctlr_el1) | 0x1005);
  show("guest translation", READ(sctlr_el1) & 1);
  load(0x100000040);
  // A fault of the first stage goes to the guest, and one of the second to the
  // hypervisor.
  load(0xc0000000);
  load(0xffffffc000000000);
  load(WINDOW + 48);
  show("two stages", load(WINDOW + 3 * PAGE));
  __asm__ volatile("hvc #2");
  show("remapped", load(WINDOW + 3 * PAGE));
  __asm__ volatile("at s1e1r, %0\n\tisb" ::"r"(WINDOW + 3 * PAGE));
  show("first stage", READ(par_el1) & 0xfffffffff001);
  END_GUEST();
}

static void guest_remaps(void) {
  show("before", load(WINDOW + 3 * PAGE));
  __asm__ volatile("hvc #6" ::: "memory");
}

static void test_guest_memory(void) {
  map2(1, (uint64_t)frames[0] | 15ul << 2 | SHARED | S2_ALL | PAGE_DESC);
  map2(2, (uint64_t)frames[0] | S2_NORMAL | S2_READ | PAGE_DESC);
  run_guest(guest_faults);
  uint32_t *code = (uint32_t *)frames[2];
  code[0] = 0x58008008;
  code[1] = 0x18008008;
  code[2] = 0x98008008;
  code[3] = 0xd65f03c0;
  __asm__ volatile("dsb ish\n\tic iallu\n\tdsb ish\n\tisb");
  map2(6, (uint64_t)frames[2] | S2_NORMAL | S2_READ | PAGE_DESC);
  run_guest(guest_emulation);
  map2(3, (uint64_t)frames[0] | S2_NORMAL | S2_ALL | PAGE_DESC);
  run_guest(guest_translation);
  // Another frame at the same intermediate address.
  run_guest(guest_remaps);
  map2(3, (uint64_t)frames[1] | S2_NORMAL | S2_ALL | PAGE_DESC);
  run_guest(guest_remaps);
  __asm__ volatile("at s12e1r, %0\n\tisb" ::"r"(WINDOW + 3 * PAGE));
  show("both stages", (READ(par_el1) & 0xfffffffff001) == (uint64_t)frames[1]);
  __asm__ volatile("at s12e1w, %0\n\tisb" ::"r"(WINDOW + 2 * PAGE));
  show("both stages fail", READ(par_el1) & 0x3ff);
}

static void guest_traps(void) {
  __asm__ volatile("wfi");
  __asm__ volatile("smc #0" ::: "x0", "x1", "x2", "x3");
  show("trapped identification", READ(id_aa64pfr0_el1));
  WRITE(mair_el1, 0x00ff);
  __asm__ volatile(".arch_extension fp\n\tfmov d0, xzr");
  show("physical timer", READ(cntp_ctl_el0));
  END_GUEST();
}

static void test_traps(void) {
  WRITE(cpacr_el1, 3 << 20);
  WRITE(cptr_el2, 0x37ff);
  WRITE(cnthctl_el2, 0);
  WRITE(hcr_el2, HCR_GUEST | HCR_TWI | HCR_TSC | HCR_TID3 | HCR_TVM);
  run_guest(guest_traps);
  WRITE(cnthctl_el2, 3);
  // The code at EL0 calls EL2 when there is no EL1, which takes no virtual
  // interrupt either.
  WRITE(hcr_el2, HCR_RW | HCR_TGE | HCR_IMO | HCR_VI);
  __asm__ volatile("mov x0, %0\n\tmov x1, #0\n\tmov x2, #0\n\tbl run"
                   :
                   : "r"(user_code)
                   : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9",
                     "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17",
                     "x18", "x30", "memory", "cc");
  WRITE(hcr_el2, HCR_GUEST);
}

static void enable_interrupts(void) {
  *reg32(GICD) = 0x12;
  *reg32(GICR + 0x14) = 0;
  while (*reg32(GICR + 0x14) & 4)
    ;
  uint64_t frame = GICR + 0x10000;
  *reg32(frame + 0x80) = ~0u;
  for (unsigned i = 0; i < 32; ++i)
    *(volatile uint8_t *)(frame + 0x400 + i) = 0xa0;
  *reg32(frame + 0x100) = 1u << 25 | 1u << 26 | 1u << 27;
  WRITE(ICC_SRE_EL2, 0xf);
  WRITE(ICC_SRE_EL1, 7);
  WRITE(ICC_PMR_EL1, 0xff);
  WRITE(ICC_CTLR_EL1, 2);
  WRITE(ICC_IGRPEN1_EL1, 1);
}

#define UNMASK() __asm__ volatile("msr daifclr, #7\n\tisb\n\tmsr daifset, #7")

static void guest_interrupts(void) {
  show("control", READ(ICC_CTLR_EL1) & 0x703);
  show("mask", READ(ICC_PMR_EL1));
  show("none", READ(ICC_IAR1_EL1));
  WRITE(ICC_PMR_EL1, 0xf0);
  WRITE(ICC_IGRPEN1_EL1, 1);
  WRITE(ICC_IGRPEN0_EL1, 1);
  show("binary points", READ(ICC_BPR0_EL1) << 8 | READ(ICC_BPR1_EL1));
  WRITE(ICC_BPR0_EL1, 0);
  WRITE(ICC_BPR1_EL1, 5);
  show("binary points", READ(ICC_BPR0_EL1) << 8 | READ(ICC_BPR1_EL1));
  WRITE(ICC_BPR1_EL1, 0);
  show("pending", READ(ISR_EL1));
  show("highest pending", READ(ICC_HPPIR1_EL1));
  UNMASK();
  show("fast first", READ(ICC_HPPIR0_EL1));
  END_GUEST();
}

// Interrupts that preempt, and those that the running priority holds back.
static void guest_preemption(void) {
  uint64_t first = READ(ICC_IAR1_EL1);
  show("acknowledged", first);
  show("active priorities", READ(ICC_AP1R0_EL1));
  show("held back", READ(ICC_IAR1_EL1));
  // The hypervisor adds one of a higher priority.
  __asm__ volatile("hvc #3");
  uint64_t second = READ(ICC_IAR1_EL1);
  show("preempts", second);
  show("active priorities", READ(ICC_AP1R0_EL1));
  WRITE(ICC_EOIR1_EL1, second);
  show("running priority", READ(ICC_RPR_EL1));
  WRITE(ICC_EOIR1_EL1, first);
  show("running priority", READ(ICC_RPR_EL1));
  // The end of an interrupt in a separate step.
  uint64_t third = READ(ICC_IAR1_EL1);
  show("acknowledged", third);
  WRITE(ICC_CTLR_EL1, 2);
  WRITE(ICC_EOIR1_EL1, third);
  show("dropped", READ(ICC_RPR_EL1));
  __asm__ volatile("hvc #4");
  WRITE(ICC_DIR_EL1, third);
  __asm__ volatile("hvc #4");
  // An interrupt that no list register has.
  WRITE(ICC_DIR_EL1, 77);
  WRITE(ICC_CTLR_EL1, 0);
  END_GUEST();
}

static void guest_direct(void) {
  show("direct", READ(ISR_EL1));
  // A pending interrupt completes a WFI, which then has no trap.
  __asm__ volatile("wfi");
  UNMASK();
  END_GUEST();
}

// A virtual FIQ that PSTATE masks does not hide a virtual IRQ.
static void guest_both(void) {
  show("both", READ(ISR_EL1));
  __asm__ volatile("msr daifclr, #2\n\tisb\n\tmsr daifset, #2");
  show("remaining", READ(ISR_EL1));
  END_GUEST();
}

// Interrupts at the limits of the priority mask, of the binary points, and of
// the INTIDs.
static void guest_limits(void) {
  WRITE(ICC_CTLR_EL1, 1);
  WRITE(ICC_BPR0_EL1, 7);
  show("common binary point", READ(ICC_BPR1_EL1));
  WRITE(ICC_BPR0_EL1, 0);
  WRITE(ICC_CTLR_EL1, 0);
  WRITE(ICC_PMR_EL1, 0x90);
  show("at the mask", READ(ICC_IAR1_EL1));
  WRITE(ICC_PMR_EL1, 0x98);
  uint64_t intid = READ(ICC_IAR1_EL1);
  show("below the mask", intid);
  // The hypervisor removes the interrupt, whose end does not count.
  __asm__ volatile("hvc #0");
  WRITE(ICC_EOIR1_EL1, intid);
  WRITE(ICC_CTLR_EL1, 2);
  WRITE(ICC_DIR_EL1, intid);
  WRITE(ICC_CTLR_EL1, 0);
  END_GUEST();
}

// The guest masks its interrupts, but not those of the hypervisor.
static void guest_masked(void) {
  while (!physical_interrupts)
    ;
  END_GUEST();
}

static uint64_t offset;

static void guest_timer(void) {
  // The virtual counter started when the hypervisor chose its offset.
  uint64_t virtual = READ(cntvct_el0), physical = READ(cntpct_el0);
  show("offset", physical - virtual >= offset && virtual < physical);
  WRITE(cntv_tval_el0, READ(cntfrq_el0) / 1000);
  WRITE(cntv_ctl_el0, 1);
  while (!(READ(cntv_ctl_el0) & 4))
    __asm__ volatile("wfi");
  UNMASK();
  show("timer", READ(cntv_ctl_el0));
  END_GUEST();
}

static void show_lists(const char *name) {
  show(name, READ(ich_lr0_el2));
  show("empty", READ(ich_elrsr_el2) & 15);
}

static void clear_lists(void) {
  WRITE(ich_lr0_el2, 0);
  WRITE(ich_lr1_el2, 0);
  WRITE(ich_lr2_el2, 0);
  WRITE(ich_lr3_el2, 0);
  WRITE(ich_ap0r0_el2, 0);
  WRITE(ich_ap1r0_el2, 0);
}

static void test_virtual_interrupts(void) {
  enable_interrupts();
  WRITE(ich_hcr_el2, 1);
  WRITE(ich_vmcr_el2, 0);
  clear_lists();
  // One interrupt of each group.
  WRITE(ich_lr0_el2, LR(1, 0x90, 40));
  WRITE(ich_lr1_el2, LR(0, 0xa0, 41));
  show("reasons", READ(ich_misr_el2));
  run_guest(guest_interrupts);
  show("controls", READ(ich_vmcr_el2));
  show_lists("list");

  WRITE(ich_lr0_el2, LR(1, 0x90, 42));
  WRITE(ich_lr1_el2, LR(1, 0x90, 43));
  run_guest(guest_preemption);
  show("count", READ(ich_hcr_el2));

  // The interrupts that HCR_EL2 holds.
  clear_lists();
  WRITE(hcr_el2, HCR_GUEST | HCR_TWI | HCR_VI);
  run_guest(guest_direct);
  WRITE(hcr_el2, HCR_GUEST | HCR_TWI | HCR_VSE);
  run_guest(guest_direct);
  show("system error", READ(hcr_el2) & HCR_VSE);
  WRITE(hcr_el2, HCR_GUEST | HCR_VI | HCR_VF);
  run_guest(guest_both);
  WRITE(hcr_el2, HCR_GUEST);

  WRITE(ich_hcr_el2, 1);
  WRITE(ich_vmcr_el2, 0xf0000002);
  WRITE(ich_lr0_el2, LR(1, 0x90, 8200));
  run_guest(guest_limits);
  show("count", READ(ich_hcr_el2));
}

static void start_host_timer(void) {
  physical_interrupts = 0;
  WRITE(cnthp_cval_el2, READ(cntpct_el0) + READ(cntfrq_el0) / 20000);
  WRITE(cnthp_ctl_el2, 1);
}

static void test_routing(void) {
  start_host_timer();
  run_guest(guest_masked);
  // The same interrupt in group 0, which HCR_EL2 routes separately.
  uint64_t frame = GICR + 0x10000;
  *reg32(frame + 0x80) = ~(1u << 26);
  *reg32(GICD) = 0x13;
  WRITE(ICC_IGRPEN0_EL1, 1);
  WRITE(hcr_el2, HCR_RW | HCR_VM | HCR_FMO);
  start_host_timer();
  run_guest(guest_masked);
  WRITE(hcr_el2, HCR_GUEST);
  *reg32(frame + 0x80) = ~0u;
}

static void guest_maintenance(void) {
  // The end of the interrupt causes a maintenance interrupt of the hypervisor.
  UNMASK();
  show("after maintenance", READ(ICC_RPR_EL1));
  END_GUEST();
}

static void test_maintenance(void) {
  clear_lists();
  WRITE(ich_hcr_el2, 1);
  WRITE(ich_vmcr_el2, 0xf0000002);
  WRITE(ich_lr1_el2, LR(1, 0x80, 44) | 1ul << 41);
  run_guest(guest_maintenance);
  // The other reasons, one at a time, with both groups enabled or disabled.
  for (int i = 1; i < 8; ++i) {
    WRITE(ich_vmcr_el2, i % 2 ? 0 : 3);
    WRITE(ich_hcr_el2, 1ul << i | 1 | 1ul << 27);
    show("reason", READ(ich_misr_el2));
  }
  WRITE(ich_hcr_el2, 0);
}

static void test_timers(void) {
  clear_lists();
  WRITE(ich_hcr_el2, 1);
  WRITE(ich_vmcr_el2, 0xf0000002);
  offset = READ(cntpct_el0);
  WRITE(cntvoff_el2, offset);
  forward_timer = 1;
  physical_interrupts = 0;
  run_guest(guest_timer);
  forward_timer = 0;
  show("forwarded", (uint64_t)physical_interrupts);
  show("list", READ(ich_lr0_el2));
  show("active", *reg32(GICR + 0x10300));
  WRITE(ich_hcr_el2, 0);
  // The timer of EL2, whose interrupt EL2 takes itself.
  start_host_timer();
  while (!physical_interrupts)
    __asm__ volatile("wfi\n\tmsr daifclr, #2\n\tisb\n\tmsr daifset, #2");
}

// Maps the program and the serial port with pages. Without a block in the lower
// half of the addresses, an invalidation of one address discards little else.
static void map_with_pages(uint64_t *table, uint64_t (*levels)[512],
                           uint64_t device, uint64_t normal) {
  table[0] = (uint64_t)levels[0] | TABLE;
  levels[0][UART >> 21] = (uint64_t)levels[1] | TABLE;
  levels[1][0] = UART | device | PAGE_DESC;
  table[1] = (uint64_t)levels[2] | TABLE;
  levels[2][1] = (uint64_t)levels[3] | TABLE;
  for (unsigned i = 0; i < 512; ++i)
    levels[3][i] = (0x40200000 + i * PAGE) | normal | PAGE_DESC;
}

TABLE_OF(guest_middle);

static void guest_blocks(void) {
  show("in a block", load(WINDOW + 3 * PAGE));
  // The invalidation of another address in the block.
  guest_middle[0] = 0;
  __asm__ volatile("dsb ishst\n\ttlbi vaae1is, %0\n\tdsb ish\n\tisb" ::"r"(
      (WINDOW + 9 * PAGE) >> 12));
  load(WINDOW + 3 * PAGE);
  END_GUEST();
}

static void test_invalidation(void) {
  static uint64_t levels[3][4][512] __attribute__((aligned(4096)));
  TABLE_OF(other);
  TABLE_OF(other_middle);
  TABLE_OF(other_window);
  // Two virtual machines whose memory differs, without an invalidation between
  // them.
  other[0] = stage2[0];
  other[1] = stage2[1];
  other[WINDOW >> 30] = (uint64_t)other_middle | TABLE;
  other_middle[0] = (uint64_t)other_window | TABLE;
  other_window[3] = (uint64_t)frames[0] | S2_NORMAL | S2_ALL | PAGE_DESC;
  WRITE(vttbr_el2, 2ul << 48 | (uint64_t)other);
  __asm__ volatile("tlbi vmalls12e1\n\tdsb nsh\n\tisb");
  run_guest(guest_remaps);
  WRITE(vttbr_el2, 1ul << 48 | (uint64_t)stage2);
  run_guest(guest_remaps);
  WRITE(vttbr_el2, 2ul << 48 | (uint64_t)other);
  run_guest(guest_remaps);
  WRITE(vttbr_el2, 1ul << 48 | (uint64_t)stage2);

  // A block of the first stage over pages of the second.
  WRITE(sctlr_el2, READ(sctlr_el2) & ~1ul);
  map_with_pages(host_table, levels[0], DEVICE | NORMAL | XN, NORMAL);
  map_with_pages(guest_table, levels[1], DEVICE | NORMAL | XN, NORMAL);
  map_with_pages(stage2, levels[2], S2_DEVICE | S2_ALL, S2_NORMAL | S2_ALL);
  guest_middle[0] = WINDOW | NORMAL | VALID;
  guest_table[WINDOW >> 30] = (uint64_t)guest_middle | TABLE;
  __asm__ volatile(
      "dsb ish\n\ttlbi alle2\n\ttlbi vmalls12e1\n\tdsb ish\n\tisb");
  WRITE(sctlr_el2, READ(sctlr_el2) | 1);
  run_guest(guest_blocks);
}

static uint64_t call_firmware(uint64_t function) {
  register uint64_t x0 __asm__("x0") = function;
  __asm__ volatile("smc #0" : "+r"(x0)::"x1", "x2", "x3", "memory");
  return x0;
}

void main(void) {
  print("hello\n");
  test_host_exceptions();
  test_host_translation();
  enable_stage2();
  run_guest(guest_basics);
  test_guest_memory();
  test_traps();
  test_virtual_interrupts();
  test_maintenance();
  test_routing();
  test_timers();
  test_invalidation();
  show("firmware", call_firmware(0x84000000) >> 16);
}
