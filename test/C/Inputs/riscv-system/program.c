// A bare-metal program that polls the serial port and takes the traps of a
// system: an illegal instruction, a misaligned atomic, and the timer in
// machine mode, and under Sv39 in supervisor mode a page fault, which it
// handles by mapping the page, a stale translation that SFENCE.VMA discards,
// accesses that a device does not take, and an environment call. It prints
// what each trap reports to the serial port and ends through tohost. With a
// device tree, it instead prints the first words of the tree and of an image
// and a line of its input, and writes the word of the image to the test
// finisher.

#include <stdint.h>

#define FINISHER ((volatile uint32_t *)0x100000)
#define IMAGE ((volatile uint32_t *)0x81000000)
#define UART ((volatile uint8_t *)0x10000000)
#define MSIP ((volatile uint32_t *)0x2000000)
#define MTIMECMP ((volatile uint64_t *)0x2004000)
#define MTIME ((volatile uint64_t *)0x200bff8)

#define READ(csr)                                                              \
  ({                                                                           \
    uint64_t v;                                                                \
    __asm__ volatile("csrr %0, " #csr : "=r"(v));                              \
    v;                                                                         \
  })
#define WRITE(csr, v) __asm__ volatile("csrw " #csr ", %0" : : "r"(v))
#define SET(csr, v) __asm__ volatile("csrs " #csr ", %0" : : "r"(v))
#define CLEAR(csr, v) __asm__ volatile("csrc " #csr ", %0" : : "r"(v))

// Hidden symbols are addressed relative to the PC, so the program runs at any
// address without relocation.
#pragma GCC visibility push(hidden)
extern volatile uint64_t tohost;
void machine_vector(void);
void supervisor_vector(void);
#pragma GCC visibility pop

static void print(const char *s) {
  while (*s)
    *UART = *s++;
}

static void print_hex(uint64_t v) {
  for (int shift = 60; shift >= 0; shift -= 4)
    *UART = "0123456789abcdef"[v >> shift & 15];
}

static void report(const char *name, uint64_t v) {
  print(name);
  print(" ");
  print_hex(v);
  print("\n");
}

enum { V = 1, R = 2, W = 4, X = 8, A = 64, D = 128 };

// The root maps the RAM and the devices to themselves with gigapages, and
// the gigapage at WINDOW through the two lower levels.
#define WINDOW UINT64_C(0x40000000)
static uint64_t root[512] __attribute__((aligned(4096)));
static uint64_t middle[512] __attribute__((aligned(4096)));
static uint64_t leaf[512] __attribute__((aligned(4096)));
static volatile uint64_t first[512] __attribute__((aligned(4096)));
static volatile uint64_t second[512] __attribute__((aligned(4096)));

static uint64_t pte(volatile void *page, uint64_t flags) {
  return (uint64_t)page >> 12 << 10 | flags | V;
}

static volatile int ticks;
static uint64_t atomic[2] __attribute__((aligned(16)));

uint64_t machine_trap(uint64_t cause, uint64_t value, uint64_t pc) {
  if (cause == (UINT64_C(1) << 63 | 7)) {
    ++ticks;
    *MTIMECMP = UINT64_MAX;
    return pc;
  }
  report("machine cause", cause);
  if (cause == 9) {
    report("instret grows", READ(minstret) > 100);
    tohost = 1;
  }
  if (value == (uint64_t)atomic + 4)
    report("misaligned", 1);
  else
    report("machine value", value);
  return pc + 4;
}

uint64_t supervisor_trap(uint64_t cause, uint64_t value, uint64_t pc) {
  report("supervisor cause", cause);
  report("supervisor value", value);
  leaf[1] = pte(first, R | W | A | D);
  __asm__ volatile("sfence.vma %0, zero" : : "r"(value));
  return pc;
}

static void store(uint64_t address) {
  __asm__ volatile(".option push\n.option norvc\nsd %0, (%0)\n.option pop"
                   : : "r"(address));
}

static void load(uint64_t address) {
  __asm__ volatile(".option push\n.option norvc\nld zero, (%0)\n.option pop"
                   : : "r"(address));
}

static void supervisor(void) {
  volatile uint64_t *page = (volatile uint64_t *)(WINDOW + 0x1000);
  report("first", page[1]);
  page[1] = 0x33;
  report("written", first[1]);
  leaf[1] = pte(second, R | W | A | D);
  __asm__ volatile("sfence.vma");
  report("second", page[1]);

  // A store of 8 bytes, of which 3 are in RAM and 5 at the CLINT.
  leaf[2] = pte((void *)0x2000000, R | W | A | D);
  store((WINDOW + 0x2000) - 3);
  // A page table in the CLINT, whose first entry maps the RAM.
  root[3] = pte((void *)0x2004000, 0);
  load(UINT64_C(3) << 30);
  __asm__ volatile("ecall");
}

int main(uint64_t hart, const volatile uint32_t *device_tree) {
  WRITE(mtvec, machine_vector);
  print("hello\n");
  if (device_tree) {
    report("hart", hart);
    report("device tree", device_tree[0]);
    report("image", IMAGE[0]);
    char c;
    do {
      while (!(UART[5] & 1))
        ;
      c = UART[0];
      *UART = c;
    } while (c != '\n');
    *FINISHER = IMAGE[0];
  }
  __asm__ volatile(".option push\n.option norvc\nunimp\n.option pop");

  __asm__ volatile(".option push\n.option norvc\n"
                   "amoswap.d zero, zero, (%0)\n.option pop"
                   : : "r"((uint64_t)atomic + 4));

  UART[1] = 2;
  report("empty", UART[2]);
  UART[1] = 0;
  report("none", UART[2]);
  tohost = UINT64_C(0x0100) << 48;
  report("accepted", tohost == 0);

  uint64_t start = *MTIME;
  *MTIMECMP = start + 100000;
  SET(mie, 1 << 7 | 1 << 3);
  *MSIP = 1;
  __asm__ volatile("wfi");
  report("woken", *MTIME - start < 100);
  *MSIP = 0;
  SET(mstatus, 1 << 3);
  while (!ticks)
    __asm__ volatile("wfi");
  CLEAR(mstatus, 1 << 3);
  report("ticks", ticks);
  report("waited", *MTIME - start >= 100000);

  first[1] = 0x11;
  second[1] = 0x22;
  root[0] = pte(0, R | W | A | D);
  root[1] = pte(middle, 0);
  root[2] = pte((void *)0x80000000, R | W | X | A | D);
  middle[0] = pte(leaf, 0);
  *MTIMECMP = pte((void *)0x80000000, R | W);
  WRITE(satp, UINT64_C(8) << 60 | (uint64_t)root >> 12);
  WRITE(stvec, supervisor_vector);
  WRITE(medeleg, 1 << 13);
  WRITE(mepc, supervisor);
  CLEAR(mstatus, 3 << 11);
  SET(mstatus, 1 << 11);
  __asm__ volatile("mret");
  return 0;
}
