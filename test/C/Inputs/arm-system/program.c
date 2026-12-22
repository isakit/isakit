// A program for the system runtime, which prints what it observes of
// exceptions, address translation, interrupts, and timers. It also runs on the
// virt machine of QEMU with a GICv3, where a misaligned access to Device memory
// may succeed.

typedef unsigned char uint8_t;
typedef unsigned int uint32_t;
typedef unsigned long uint64_t;

#define UART 0x09000000ul
#define GICD 0x08000000ul
#define GICR 0x080a0000ul
#define PAGE 4096ul
// An address where the machine has nothing.
#define NOTHING 0x0e000000ul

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

extern uint64_t tables[8][512];
extern char user_stack_top[], user_code[], user_steps[], user_done[];
void run_user(uint64_t entry, uint64_t stack, uint64_t spsr);

static volatile int interrupts, expected_interrupt;

static void handle_interrupt(void) {
  uint64_t intid = READ(ICC_IAR1_EL1);
  show("interrupt", intid);
  show("running priority", READ(ICC_RPR_EL1));
  if (intid == 27)
    WRITE(cntv_ctl_el0, 0);
  if (intid == 30)
    WRITE(cntp_ctl_el0, 0);
  if (intid == 33) {
    // The input of the serial port.
    while (!(*reg32(UART + 0x18) & 0x10)) {
      char c = (char)*reg32(UART);
      print("typed ");
      put(c);
      put('\n');
    }
  }
  WRITE(ICC_EOIR1_EL1, intid);
  if ((int)intid == expected_interrupt)
    ++interrupts;
}

// Reports an exception and returns the address to resume at, which is after
// the instruction.
uint64_t handle_exception(uint64_t vector) {
  uint64_t pc = READ(elr_el1), esr = READ(esr_el1), class = esr >> 26;
  if (vector % 0x200 == 0x80) {
    handle_interrupt();
    return pc;
  }
  show("vector", vector);
  show("syndrome", esr);
  // The aborts and the misaligned PC set the fault address.
  if (class == 0x20 || class == 0x21 || class == 0x22 || class == 0x24 ||
      class == 0x25)
    show("address", READ(far_el1) & 0xfff);
  // A software step, which continues with the next one.
  if (class == 0x32) {
    show("step to", pc & 0xff);
    WRITE(spsr_el1, READ(spsr_el1) | 1ul << 21);
    return pc;
  }
  if (vector >= 0x400 && (class == 0x15 || class == 0x20)) {
    // The end of the code at EL0. The return goes to EL1 with SP_EL1.
    WRITE(spsr_el1, 0x3c5);
    return (uint64_t)user_done;
  }
  // The address of an SVC is that of the next instruction already, and a fetch
  // that faulted resumes where jump has said.
  if (class == 0x15)
    return pc;
  if (class == 0x21 || class == 0x22)
    return READ(tpidr_el1);
  // The instruction after an illegal exception return has not run.
  if (class == 0x0e) {
    WRITE(spsr_el1, READ(spsr_el1) & ~(1ul << 20));
    return pc;
  }
  return pc + 4;
}

// Jumps to an address whose fetch faults, and continues after the jump.
static void jump(uint64_t address) {
  __asm__ volatile("adr x9, 1f\n\t"
                   "msr tpidr_el1, x9\n\t"
                   "br %0\n"
                   "1:"
                   :
                   : "r"(address)
                   : "x9", "memory");
}

static uint64_t load(uint64_t address) {
  uint64_t value = 0;
  __asm__ volatile("ldr %0, [%1]" : "+r"(value) : "r"(address) : "memory");
  return value;
}

static void store(uint64_t address, uint64_t value) {
  __asm__ volatile("str %0, [%1]" ::"r"(value), "r"(address) : "memory");
}

static void invalidate(uint64_t address) {
  __asm__ volatile(
      "dsb ishst\n\ttlbi vaae1is, %0\n\tdsb ish\n\tisb" ::"r"(address >> 12));
}

#define VALID 1ul
#define TABLE 3ul
#define PAGE_DESC 3ul
#define ACCESSED (1ul << 10)
#define SHARED (3ul << 8)
#define USER (1ul << 6)
#define READ_ONLY (1ul << 7)
#define DEVICE (1ul << 2)
#define UXN (1ul << 54)
#define PXN (1ul << 53)
#define NORMAL (ACCESSED | SHARED)

// The virtual address of the pages of the tests, and the physical addresses
// that they map.
#define WINDOW 0x100000000ul
static char frames[4][PAGE] __attribute__((aligned(4096)));

static uint64_t *window;

static void map(unsigned page, uint64_t descriptor) {
  window[page] = descriptor;
  invalidate(WINDOW + page * PAGE);
}

static void enable_translation(void) {
  uint64_t *high = tables[0], *low = tables[1], *middle = tables[2];
  window = tables[3];
  // Virtual addresses of 39 bits start at level 1, whose entries map 1 GB.
  low[0] = 0 | DEVICE | NORMAL | VALID | UXN | PXN;
  low[1] = 0x40000000 | NORMAL | VALID | UXN;
  low[WINDOW >> 30] = (uint64_t)middle | TABLE;
  middle[0] = (uint64_t)window | TABLE;
  // A block of 2 MB.
  middle[1] = 0x40200000 | NORMAL | VALID | UXN | PXN;
  WRITE(mair_el1, 0x00ff);
  WRITE(tcr_el1, 0x5b5193519);
  WRITE(ttbr0_el1, (uint64_t)low);
  WRITE(ttbr1_el1, (uint64_t)high);
  __asm__ volatile("tlbi vmalle1\n\tdsb nsh\n\tisb");
  WRITE(sctlr_el1, READ(sctlr_el1) | 0x1005);
}

// Returns to EL2, which does not exist, so that the next instruction takes an
// Illegal Execution state exception.
static void return_illegally(void) {
  __asm__ volatile("adr x9, 1f\n\t"
                   "msr elr_el1, x9\n\t"
                   "mov x9, #0x3c9\n\t"
                   "msr spsr_el1, x9\n\t"
                   "eret\n"
                   "1:" ::
                       : "x9", "memory");
}

static void test_exceptions(void) {
  show("level", READ(CurrentEL));
  __asm__ volatile("svc #7");
  __asm__ volatile("brk #9");
  // A register of EL2.
  __asm__ volatile("mrs x0, sctlr_el2" ::: "x0");
  __asm__ volatile(".inst 0" ::: "memory");
  jump((uint64_t)user_code + 2);
  return_illegally();
  load(NOTHING);
  // An encoding that is reserved for an identification register.
  uint64_t id = 1;
  __asm__ volatile("mrs %0, s3_0_c0_c7_7" : "=r"(id));
  show("reserved register", id);
  // Floating point is off after the reset of the program.
  WRITE(cpacr_el1, 0);
  __asm__ volatile(".arch_extension fp\n\tfmov d0, xzr");
  WRITE(cpacr_el1, 3 << 20);
  __asm__ volatile(".arch_extension fp\n\tfmov d0, %0" ::"r"(5ul));
  uint64_t d;
  __asm__ volatile(".arch_extension fp\n\tfadd d1, d0, d0\n\tfmov %0, d0"
                   : "=r"(d));
  show("floating point", d);
}

static void test_translation(void) {
  uint64_t *frame = (uint64_t *)frames;
  frame[0] = 0x11;
  frame[PAGE / 8] = 0x22;
  enable_translation();
  show("translation", READ(sctlr_el1) & 1);
  // A translation fault, an access flag fault, and a permission fault.
  load(WINDOW + 8);
  map(0, (uint64_t)frames[0] | SHARED | PAGE_DESC | UXN | PXN);
  load(WINDOW + 16);
  map(0, (uint64_t)frames[0] | NORMAL | READ_ONLY | PAGE_DESC | UXN | PXN);
  show("first", load(WINDOW));
  store(WINDOW + 24, 1);
  jump(WINDOW + 32);
  // Another frame at the same address.
  map(0, (uint64_t)frames[1] | NORMAL | PAGE_DESC | UXN | PXN);
  show("second", load(WINDOW));
  store(WINDOW, 0x33);
  show("written", frame[PAGE / 8]);
  // An access that crosses into a page that is not mapped, and one that
  // crosses into one that is.
  store(WINDOW + PAGE - 4, 0x44);
  map(1, (uint64_t)frames[0] | NORMAL | PAGE_DESC | UXN | PXN);
  store(WINDOW + PAGE - 4, 0x5566778899aabbcc);
  show("crossed", load(WINDOW + PAGE - 4));
  show("low part", *(uint32_t *)(frames[1] + PAGE - 4));
  show("high part", *(uint32_t *)frames[0]);
  // A misaligned access to Device memory.
  map(2, (uint64_t)frames[2] | DEVICE | NORMAL | PAGE_DESC | UXN | PXN);
  load(WINDOW + 2 * PAGE + 1);
  // An invalidation of one address in a block invalidates the block.
  uint64_t block = WINDOW + 0x200000;
  uint64_t in_block = block + ((uint64_t)frames - 0x40200000);
  show("block", load(in_block + PAGE));
  tables[2][1] = 0;
  invalidate(block);
  load(in_block + PAGE);
  // DC ZVA.
  frame[2 * PAGE / 8 + 7] = 0x77;
  frame[2 * PAGE / 8 + 8] = 0x88;
  __asm__ volatile("dc zva, %0" ::"r"(frames[2] + 24) : "memory");
  show("zeroed", frame[2 * PAGE / 8 + 7]);
  show("kept", frame[2 * PAGE / 8 + 8]);
  // The result of a translation, without the attributes, and its failure.
  __asm__ volatile("at s1e1r, %0\n\tisb" ::"r"(WINDOW + PAGE));
  show("translated", (READ(par_el1) & 0xfffffffff000) == (uint64_t)frames[0]);
  __asm__ volatile("at s1e1r, %0\n\tisb" ::"r"(WINDOW + 5 * PAGE));
  show("failed", READ(par_el1) & 0x7f);
}

// Accesses of vectors and atomic operations, whose instructions the compiler
// does not use.
static void test_accesses(void) {
  uint64_t *frame = (uint64_t *)frames[2], a, b;
  for (int i = 0; i < 4; ++i)
    frame[i] = 0x1111111111111111ul * (uint64_t)(i + 1);
  __asm__ volatile(".arch_extension simd\n\t"
                   "ld2 {v0.2d, v1.2d}, [%2]\n\t"
                   "fmov %0, d0\n\t"
                   "fmov %1, d1\n\t"
                   "st2 {v0.2d, v1.2d}, [%3]"
                   : "=&r"(a), "=&r"(b)
                   : "r"(frame), "r"(frame + 8)
                   : "memory");
  show("even", a);
  show("odd", b);
  show("interleaved", frame[10]);
  __asm__ volatile(".arch_extension lse\n\tldadd %2, %0, [%1]"
                   : "=&r"(a)
                   : "r"(frame), "r"(1ul)
                   : "memory");
  show("before the addition", a);
  show("after the addition", frame[0]);
  // An atomic operation where the machine has nothing, on Normal memory.
  map(11, NOTHING | NORMAL | PAGE_DESC | UXN | PXN);
  __asm__ volatile(".arch_extension lse\n\tldadd %1, xzr, [%0]"
                   :
                   : "r"(WINDOW + 11 * PAGE), "r"(1ul)
                   : "memory");
  // A vector that crosses from the RAM into the registers of a device.
  map(12, (uint64_t)frames[2] | NORMAL | PAGE_DESC | UXN | PXN);
  map(13, GICD | NORMAL | PAGE_DESC | UXN | PXN);
  *(uint32_t *)(frames[2] + PAGE - 4) = 0x12345678;
  __asm__ volatile(".arch_extension simd\n\tldr q0, [%1]\n\tfmov %0, d0"
                   : "=r"(a)
                   : "r"(WINDOW + 13 * PAGE - 4)
                   : "memory");
  show("before the device", a & 0xffffffff);
}

static int store_exclusive(uint64_t *address, int clear) {
  uint64_t value;
  int status;
  __asm__ volatile("ldxr %0, [%2]\n\t"
                   "cbz %w3, 1f\n\t"
                   "clrex\n"
                   "1: add %0, %0, #1\n\t"
                   "stxr %w1, %0, [%2]"
                   : "=&r"(value), "=&r"(status)
                   : "r"(address), "r"(clear)
                   : "memory");
  return status;
}

static void test_exclusives(void) {
  static uint64_t word;
  show("exclusive", (uint64_t)store_exclusive(&word, 0));
  show("cleared", (uint64_t)store_exclusive(&word, 1));
  show("word", word);
  // An exception return clears the monitor.
  int status;
  __asm__ volatile("ldxr x9, [%1]\n\t"
                   "svc #1\n\t"
                   "stxr %w0, x9, [%1]"
                   : "=&r"(status)
                   : "r"(&word)
                   : "x9", "memory");
  show("after exception", (uint64_t)status);
}

// Runs code on the page of EL0 with the addresses of a page of EL1 and a
// read-only page.
static void enter_user(const char *code, uint64_t spsr) {
  register uint64_t secret __asm__("x20") = (uint64_t)&tables[1][0];
  register uint64_t read_only __asm__("x21") = WINDOW + 10 * PAGE;
  __asm__ volatile("mov x0, %0\n\tmov x1, %1\n\tmov x2, %2\n\tbl run_user"
                   :
                   : "r"(WINDOW + 8 * PAGE + (uint64_t)(code - user_code)),
                     "r"(WINDOW + 10 * PAGE), "r"(spsr), "r"(secret),
                     "r"(read_only)
                   : "x0", "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9",
                     "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17",
                     "x18", "x30", "memory", "cc");
}

static void test_user(void) {
  // The code and the stack, which only EL0 may use, and a read-only page.
  map(8, (uint64_t)user_code | NORMAL | USER | READ_ONLY | PAGE_DESC | PXN);
  map(9, ((uint64_t)user_stack_top - PAGE) | NORMAL | USER | PAGE_DESC | UXN |
             PXN);
  map(10,
      (uint64_t)frames[3] | NORMAL | USER | READ_ONLY | PAGE_DESC | UXN | PXN);
  WRITE(cntkctl_el1, 0);
  enter_user(user_code, 0x3c0);
  show("back at level", READ(CurrentEL));
  // Software step of the code at EL0.
  WRITE(oslar_el1, 0);
  WRITE(mdscr_el1, 1);
  enter_user(user_steps, 0x3c0 | 1ul << 21);
  WRITE(mdscr_el1, 0);
}

static void enable_interrupts(void) {
  // The Distributor, and the interrupts of the serial port.
  *reg32(GICD) = 0x12;
  *reg32(GICD + 0x84) = ~0u;
  *(volatile uint8_t *)(GICD + 0x400 + 33) = 0x80;
  *reg32(GICD + 0x104) = 1u << 1;
  // The Redistributor, the SGIs, and the virtual timer.
  *reg32(GICR + 0x14) = 0;
  while (*reg32(GICR + 0x14) & 4)
    ;
  uint64_t frame = GICR + 0x10000;
  *reg32(frame + 0x80) = ~0u;
  *(volatile uint8_t *)(frame + 0x400 + 3) = 0xa0;
  *(volatile uint8_t *)(frame + 0x400 + 27) = 0x90;
  *(volatile uint8_t *)(frame + 0x400 + 30) = 0x90;
  *reg32(frame + 0x100) = 1u << 30 | 1u << 27 | 1u << 3;
  WRITE(ICC_SRE_EL1, 7);
  WRITE(ICC_PMR_EL1, 0xff);
  WRITE(ICC_IGRPEN1_EL1, 1);
}

static void test_interrupts(void) {
  enable_interrupts();
  show("priority", *(volatile uint8_t *)(GICR + 0x10400 + 27));
  // An SGI, which waits until PSTATE allows it.
  expected_interrupt = 3;
  WRITE(ICC_SGI1R_EL1, 3ul << 24 | 1);
  show("masked", (uint64_t)interrupts);
  show("highest pending", READ(ICC_HPPIR1_EL1));
  __asm__ volatile("msr daifclr, #2\n\tisb\n\tmsr daifset, #2");
  show("taken", (uint64_t)interrupts);
  show("none pending", READ(ICC_IAR1_EL1));
  // The priority mask.
  WRITE(ICC_PMR_EL1, 0xa0);
  WRITE(ICC_SGI1R_EL1, 3ul << 24 | 1);
  __asm__ volatile("msr daifclr, #2\n\tisb\n\tmsr daifset, #2");
  show("below the mask", (uint64_t)interrupts);
  WRITE(ICC_PMR_EL1, 0xff);
  __asm__ volatile("msr daifclr, #2\n\tisb\n\tmsr daifset, #2");
  show("above the mask", (uint64_t)interrupts);
  // The lowest priority, which the mask of all ones excludes.
  *(volatile uint8_t *)(GICR + 0x10400 + 3) = 0xf8;
  WRITE(ICC_SGI1R_EL1, 3ul << 24 | 1);
  show("lowest priority", READ(ICC_IAR1_EL1));
  *(volatile uint8_t *)(GICR + 0x10400 + 3) = 0xa0;
  __asm__ volatile("msr daifclr, #2\n\tisb\n\tmsr daifset, #2");
  // The timer ends a WFI although PSTATE masks the interrupt.
  expected_interrupt = 27;
  interrupts = 0;
  uint64_t frequency = READ(cntfrq_el0), begin = READ(cntvct_el0);
  WRITE(cntv_tval_el0, frequency / 100);
  WRITE(cntv_ctl_el0, 1);
  while (!(READ(cntv_ctl_el0) & 4))
    __asm__ volatile("wfi");
  uint64_t waited = READ(cntvct_el0) - begin;
  show("waited", waited >= frequency / 100 && waited < frequency);
  show("not taken", (uint64_t)interrupts);
  __asm__ volatile("msr daifclr, #2\n\tisb\n\tmsr daifset, #2");
  show("timer", (uint64_t)interrupts);
  // The physical timer.
  expected_interrupt = 30;
  WRITE(cntp_cval_el0, READ(cntpct_el0) + frequency / 1000);
  WRITE(cntp_ctl_el0, 1);
  __asm__ volatile("msr daifclr, #2\n\tisb");
  while (interrupts == 1)
    __asm__ volatile("wfi");
  __asm__ volatile("msr daifset, #2");
  show("physical timer", (uint64_t)interrupts);
}

static uint64_t call_firmware(uint64_t function) {
  register uint64_t x0 __asm__("x0") = function;
  __asm__ volatile("hvc #0" : "+r"(x0)::"x1", "x2", "x3", "memory");
  return x0;
}

static void test_input(void) {
  // The receive interrupts of the serial port.
  expected_interrupt = 33;
  interrupts = 0;
  *reg32(UART + 0x2c) = 0x60;
  *reg32(UART + 0x30) = 0x301;
  *reg32(UART + 0x38) = 0x50;
  while (!interrupts)
    __asm__ volatile("wfi\n\tmsr daifclr, #2\n\tisb\n\tmsr daifset, #2");
}

void main(void) {
  print("hello\n");
  test_exceptions();
  test_translation();
  test_accesses();
  test_exclusives();
  test_user();
  test_interrupts();
  show("firmware", call_firmware(0x84000000) >> 16);
#ifdef INPUT
  test_input();
#else
  (void)test_input;
#endif
}
