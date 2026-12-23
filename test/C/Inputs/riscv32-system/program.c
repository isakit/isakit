// A bare-metal program for what is particular to a system of RV32: the CSRs
// that hold the high halves of others, a timer of two words, and Sv32. It
// prints what it observes to the serial port, and ends through the test
// finisher. It also runs on the virt machine of QEMU with a processor without
// PMP, which does not have medelegh and does not inhibit counters.

#include <stdint.h>

#define FINISHER ((volatile uint32_t *)0x100000)
#define UART ((volatile uint8_t *)0x10000000)
#define MSIP ((volatile uint32_t *)0x2000000)
#define MTIMECMP ((volatile uint32_t *)0x2004000)
#define MTIME ((volatile uint32_t *)0x200bff8)

#define READ(csr)                                                              \
  ({                                                                           \
    uint32_t v;                                                                \
    __asm__ volatile("csrr %0, " #csr : "=r"(v));                              \
    v;                                                                         \
  })
#define WRITE(csr, v) __asm__ volatile("csrw " #csr ", %0" : : "r"(v))
#define SET(csr, v) __asm__ volatile("csrs " #csr ", %0" : : "r"(v))
#define CLEAR(csr, v) __asm__ volatile("csrc " #csr ", %0" : : "r"(v))

void machine_vector(void);
void supervisor_vector(void);

static void print(const char *s) {
  while (*s)
    *UART = *s++;
}

static void show(const char *name, uint32_t v) {
  print(name);
  *UART = ' ';
  for (int shift = 28; shift >= 0; shift -= 4)
    *UART = "0123456789abcdef"[v >> shift & 15];
  *UART = '\n';
}

static volatile int ticks;
// The address at which a fetch that faults continues.
static volatile uint32_t resume;

static uint32_t handle(const char *level, uint32_t cause, uint32_t value,
                       uint32_t pc) {
  print(level);
  show(" cause", cause);
  show("  value", value);
  return cause == 12 ? resume : pc + 4;
}

uint32_t machine_trap(void) {
  uint32_t cause = READ(mcause);
  if (cause >> 31) {
    show("interrupt", cause);
    MTIMECMP[1] = 0xffffffff;
    ++ticks;
    return READ(mepc);
  }
  if (cause == 9) {
    print("done\n");
    *FINISHER = 0x5555;
    for (;;)
      continue;
  }
  return handle("machine", cause, READ(mtval), READ(mepc));
}

uint32_t supervisor_trap(void) {
  return handle("supervisor", READ(scause), READ(stval), READ(sepc));
}

static uint32_t load(uint32_t address) {
  uint32_t value = 0;
  __asm__ volatile(".option push\n.option norvc\nlw %0, (%1)\n.option pop"
                   : "+r"(value)
                   : "r"(address));
  return value;
}

static void store(uint32_t address, uint32_t value) {
  __asm__ volatile(".option push\n.option norvc\nsw %0, (%1)\n.option pop"
                   :
                   : "r"(value), "r"(address));
}

static void call(uint32_t address) {
  __asm__ volatile("lla t0, 1f\n\tsw t0, (%0)\n\tjalr %1\n1:"
                   :
                   : "r"(&resume), "r"(address)
                   : "t0", "ra", "memory");
}

static void high_halves(void) {
  print("high halves\n");
  WRITE(mstatush, 0);
  show("mstatush", READ(mstatush));
#ifndef QEMU
  // The assembler does not have the name of medelegh.
  WRITE(0x312, 0xffffffff);
  show("medelegh", READ(0x312));
#endif
  WRITE(mcountinhibit, 5);
  WRITE(mcycleh, 0x12345678);
  WRITE(mcycle, 0xfffffff0);
  show("mcycle", READ(mcycle));
  show("mcycleh", READ(mcycleh));
  show("cycleh", READ(cycleh));
  WRITE(mcountinhibit, 0);
  WRITE(minstreth, 7);
  show("instreth", READ(instreth));
#ifndef QEMU
  WRITE(mcountinhibit, 5);
  WRITE(mcycle, 0xfffffff0);
  WRITE(mcountinhibit, 0);
  for (volatile int i = 0; i < 32; ++i)
    continue;
  show("carry", READ(mcycleh));
  // Writes of one half keep the other.
  WRITE(mcountinhibit, 5);
  WRITE(minstret, 0x89abcdef);
  WRITE(minstreth, 0xcafe);
  show("minstret", READ(minstret));
  WRITE(minstret, 1);
  show("minstreth", READ(minstreth));
  WRITE(mcountinhibit, 0);
#endif
  show("mhpmcounter3h", READ(mhpmcounter3h));
  show("misa", READ(misa) >> 30);
  WRITE(mstatus, 3 << 13);
  show("dirty", READ(mstatus));
  WRITE(mstatus, 0);
}

static void timer(void) {
  print("timer\n");
  // The halves of the timer and of its comparison.
  MTIME[1] = 0;
  MTIME[0] = 0xffff0000;
  MTIME[1] = 5;
  show("mtime", MTIME[1]);
  show("timeh", READ(timeh));
  MTIMECMP[1] = 0xffffffff;
  MTIMECMP[0] = 0x1000;
  MTIMECMP[1] = 6;
  show("mtimecmp", MTIMECMP[0] ^ MTIMECMP[1]);
  show("pending", READ(mip) & 0x80);
  SET(mie, 0x80);
  SET(mstatus, 8);
  while (!ticks)
    __asm__ volatile("wfi");
  CLEAR(mstatus, 8);
  show("passed", MTIME[1]);
  show("pending", READ(mip) & 0x80);
  *MSIP = 1;
  show("software", READ(mip) & 8);
  *MSIP = 0;
}

enum { V = 1, R = 2, W = 4, X = 8, U = 16, A = 64, D = 128 };

typedef uint32_t table[1024] __attribute__((aligned(4096)));
static table root, leaf;
static volatile table pages[4];

static uint32_t pte(uint64_t physical, uint32_t flags) {
  return (uint32_t)(physical >> 12 << 10) | flags | V;
}

#define WINDOW 0x40000000u
#define PAGE 4096u

static void map(unsigned page, uint32_t entry) {
  leaf[page] = entry;
  __asm__ volatile("sfence.vma");
}

static void supervisor(void) {
  print("supervisor\n");
  show("load", load(WINDOW));
  store(WINDOW + 4, 0x55);
  show("stored", load((uint32_t)&pages[0][1]));
  show("accessed", leaf[0] & 0xff);
  show("superpage",
       load(WINDOW + 0x400000 + (uint32_t)&pages[0][0] % 0x400000));
  store(WINDOW + PAGE, 1);
  show("missing", load(WINDOW + 2 * PAGE));
  show("user", load(WINDOW + 3 * PAGE));
  SET(sstatus, 1 << 18);
  show("user", load(WINDOW + 3 * PAGE));
  CLEAR(sstatus, 1 << 18);
  show("executable", load(WINDOW + 4 * PAGE));
  SET(sstatus, 1 << 19);
  show("executable", load(WINDOW + 4 * PAGE));
  CLEAR(sstatus, 1 << 19);
  call(WINDOW + 4 * PAGE);
  call(WINDOW);
  // A physical address of 34 bits, which no memory has.
  show("beyond", load(WINDOW + 5 * PAGE));
  // A superpage that is not aligned, a reserved combination, and an access that
  // crosses into a page without a translation.
  show("misaligned", load(WINDOW + 0x800000));
  show("reserved", load(WINDOW + 6 * PAGE));
  show("crossing", load(WINDOW + 2 * PAGE - 2));
  show("top", load(0xfffffffc));
  __asm__ volatile("ecall");
}

static void translation(void) {
  print("translation\n");
  show("satp", READ(satp));
  WRITE(satp, 0x7fc00000);
  show("identifiers", READ(satp));
  WRITE(satp, 0);
  pages[0][0] = 0x11;
  pages[1][0] = 0x8067;
  pages[2][0] = 0x33;
  // Superpages of 4 MiB for the devices and the RAM.
  root[0x100000 >> 22] = pte(0, R | W | A | D);
  root[0x10000000 >> 22] = pte(0x10000000, R | W | A | D);
  root[0x80000000 >> 22] = pte(0x80000000, R | W | X | A | D);
  root[WINDOW >> 22] = pte((uint32_t)leaf, 0);
  root[(WINDOW >> 22) + 1] = pte(0x80000000, R | A | D);
  root[(WINDOW >> 22) + 2] = pte(0x80001000, R | A | D);
  root[0xffffffff >> 22] = pte((uint32_t)leaf, 0);
  map(0, pte((uint32_t)pages[0], R | W));
  map(1, pte((uint32_t)pages[0], R | A));
  map(3, pte((uint32_t)pages[2], R | U | A));
  map(4, pte((uint32_t)pages[1], X | A));
  map(5, pte(0x200000000, R | A));
  map(6, pte((uint32_t)pages[0], W | A));
  map(1023, pte((uint32_t)pages[3], R | A));
  pages[3][1023] = 0x44;
  WRITE(satp, 1u << 31 | (uint32_t)root >> 12);
  WRITE(stvec, supervisor_vector);
  WRITE(medeleg, 1 << 12 | 1 << 13 | 1 << 15);
  // A load of machine mode with the privilege of supervisor mode.
  SET(mstatus, 1 << 11 | 1 << 17);
  uint32_t value = load(WINDOW);
  CLEAR(mstatus, 1 << 17);
  show("as supervisor", value);
  WRITE(mepc, supervisor);
  __asm__ volatile("mret");
}

int main(void) {
  WRITE(mtvec, machine_vector);
  high_halves();
  timer();
  translation();
  return 0;
}
