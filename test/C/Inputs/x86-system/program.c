// A program for a model of an x86-64 system, which prints what it observes of
// the privileged instructions, address translation, and the delivery of events.
// Its output has no addresses that depend on the compiler. It also runs on the
// PC machine of QEMU, which does not check some of the accesses that the SDM
// forbids. Those that would end the program there are left out with QEMU.

typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long uint64_t;

#ifdef QEMU
#define UNLESS_QEMU(...)
#else
#define UNLESS_QEMU(...) __VA_ARGS__
#endif

#define EFER 0xc0000080
#define STAR 0xc0000081
#define LSTAR 0xc0000082
#define CSTAR 0xc0000083
#define FMASK 0xc0000084
#define FS_BASE 0xc0000100
#define GS_BASE 0xc0000101
#define KERNEL_GS_BASE 0xc0000102
#define PAT 0x277

#define CR0 0x80010033ul
#define CR4 0x620ul
#define NONCANONICAL 0x800000000000ul
// The address of the pages that pt maps.
#define WINDOW 0x1000000ul

struct frame {
  uint64_t r15, r14, r13, r12, r11, r10, r9, r8, rbp, rdi, rsi, rdx, rcx, rbx,
      rax, vector, error, rip, cs, flags, rsp, ss;
};

struct __attribute__((packed)) table_register {
  uint16_t limit;
  uint64_t base;
};

extern uint64_t pml4[], pdpt[], pd[], pt[], gdt[];
extern char vectors[], leave[], enter_iret[], syscall_entry[];
extern char ist_stack[], ist_stack_top[], user_event_stack_top[];
void enter(const uint64_t frame[5]);

static uint64_t idt[256][2] __attribute__((aligned(16)));
static struct __attribute__((packed, aligned(16))) {
  uint32_t reserved0;
  uint64_t rsp[3], reserved1, ist[7], reserved2;
  uint16_t reserved3, io_map;
  uint8_t io_bits[129];
} tss;
static uint8_t pages[3][4096] __attribute__((aligned(4096)));

// The code whose events are reported relative to its start, and the address at
// which its execution continues after an event.
static volatile uint64_t code_start, resume;

void *memcpy(void *to, const void *from, unsigned long size) {
  void *result = to;
  __asm__ volatile("rep movsb" : "+D"(to), "+S"(from), "+c"(size)::"memory");
  return result;
}

void *memset(void *to, int value, unsigned long size) {
  void *result = to;
  __asm__ volatile("rep stosb" : "+D"(to), "+c"(size) : "a"(value) : "memory");
  return result;
}

static void out8(uint16_t port, uint8_t value) {
  __asm__ volatile("outb %0, %1" ::"a"(value), "d"(port));
}

static uint8_t in8(uint16_t port) {
  uint8_t value;
  __asm__ volatile("inb %1, %0" : "=a"(value) : "d"(port));
  return value;
}

static void put(char c) {
  while (!(in8(0x3fd) & 0x20))
    continue;
  out8(0x3f8, (uint8_t)c);
}

static void print(const char *s) {
  while (*s)
    put(*s++);
}

static void hex(uint64_t value) {
  int shift = 60;
  while (shift && !(value >> shift))
    shift -= 4;
  for (; shift >= 0; shift -= 4)
    put("0123456789abcdef"[value >> shift & 15]);
}

static void field(const char *name, uint64_t value) {
  put(' ');
  print(name);
  put(' ');
  hex(value);
}

static void show(const char *name, uint64_t value) {
  print(name);
  put(' ');
  hex(value);
  put('\n');
}

#define READ_CR(n)                                                             \
  ({                                                                           \
    uint64_t value;                                                            \
    __asm__ volatile("mov %%cr" #n ", %0" : "=r"(value));                      \
    value;                                                                     \
  })

#ifdef INPUT
void handle_input(void);
#endif

// Reports an event. An event at CPL 3 ends the program of enter, unless it is a
// call of vector 0x80 with another number than 99, which returns the number
// plus one. An event of the supervisor continues at the address of resume.
void handle_event(struct frame *f) {
  uint64_t flags, here = (uint64_t)f;
  __asm__ volatile("pushfq\n\tpop %0" : "=r"(flags));
  int is_user = (f->cs & 3) == 3;
#ifdef INPUT
  if (f->vector == 0x24) {
    handle_input();
    return;
  }
#endif
  print("  vector ");
  hex(f->vector);
  field("code", f->error);
  field("cs", f->cs);
  field("ss", f->ss);
  field("flags", f->flags & 0x257700);
  // The programs of CPL 3 are at the start of the window.
  field("rip", f->rip - (f->rip >> 21 == WINDOW >> 21 ? WINDOW
                         : is_user                    ? 0
                                                      : code_start));
  if (is_user)
    field("rsp", f->rsp);
  if (is_user && f->vector == 0x80) {
    field("rax", f->rax);
    field("rcx", f->rcx & 0xffff);
  }
  if (f->vector == 14)
    field("cr2", READ_CR(2));
  // The stack of the event, its alignment, and the interrupt flag after it.
  print(here % 16 ? " misaligned" : "");
  if (here > (uint64_t)ist_stack && here < (uint64_t)ist_stack_top)
    print(" on IST");
  else if (here > (uint64_t)ist_stack_top &&
           here < (uint64_t)user_event_stack_top)
    print(" on RSP0");
  print(flags & 0x200 ? " enabled\n" : "\n");
  if (f->vector == 0x20) {
    out8(0x20, 0x20);
    return;
  }
  if (is_user) {
    if (f->vector == 0x80 && f->rax != 99) {
      ++f->rax;
      return;
    }
    f->rip = (uint64_t)leave;
    f->cs = 8;
    f->flags = 2;
    f->rsp = (uint64_t)user_event_stack_top;
    f->ss = 0x10;
    return;
  }
  f->rip = resume;
}

// Reports a system call, whose registers are RAX, R11, and RCX.
void handle_syscall(uint64_t registers[3]) {
  uint64_t cs, ss, flags;
  __asm__ volatile("mov %%cs, %0\n\tmov %%ss, %1\n\tpushfq\n\tpop %2"
                   : "=r"(cs), "=r"(ss), "=r"(flags));
  print("  system call ");
  hex(registers[0]);
  field("flags", registers[1] & 0x257700);
  field("rip", registers[2] - WINDOW);
  field("cs", cs & 0xffff);
  field("ss", ss & 0xffff);
  field("flags", flags & 0x257700);
  put('\n');
  registers[0] = 0x1234;
}

// Runs code with an operand in RDI and continues after it when an event of the
// code is reported. The code may change RAX, RBX, RCX, and RDX.
#define TRY(name, code, operand)                                               \
  do {                                                                         \
    print(name "\n");                                                          \
    __asm__ volatile("lea 7f(%%rip), %%rax\n\t"                                \
                     "mov %%rax, %0\n\t"                                       \
                     "lea 8f(%%rip), %%rax\n\t"                                \
                     "mov %%rax, %1\n"                                         \
                     "7:\n\t" code "\n8:"                                      \
                     : "=m"(code_start), "=m"(resume)                          \
                     : "D"((uint64_t)(operand))                                \
                     : "rax", "rbx", "rcx", "rdx", "memory", "cc");            \
  } while (0)

#define WRITE_CR(n, value) TRY("cr" #n " = " #value, "mov %2, %%cr" #n, value)
#define WRITE_DR(n, value) TRY("dr" #n " = " #value, "mov %2, %%db" #n, value)
#define READ_DR(n)                                                             \
  ({                                                                           \
    uint64_t value;                                                            \
    __asm__ volatile("mov %%db" #n ", %0" : "=r"(value));                      \
    value;                                                                     \
  })

static void write_msr(uint32_t msr, uint64_t value) {
  __asm__ volatile("wrmsr" ::"c"(msr), "a"((uint32_t)value),
                   "d"((uint32_t)(value >> 32)));
}

#define TRY_MSR(msr, value)                                                    \
  TRY(#msr " = " #value,                                                       \
      "mov %%edi, %%eax\n\tmov %%rdi, %%rdx\n\tshr $32, %%rdx\n\t"             \
      "mov $" STRING(msr) ", %%ecx\n\twrmsr",                                  \
      value)
#define STRING(x) STRING_OF(x)
#define STRING_OF(x) #x

static uint64_t read_msr(uint32_t msr) {
  uint32_t low, high;
  __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(msr));
  return (uint64_t)high << 32 | low;
}

static void exceptions(void) {
  print("exceptions\n");
  TRY("ud2", "ud2", 0);
  TRY("int3", "int3", 0);
  TRY("int 0x85", "int $0x85", 0);
  TRY("divide", "xor %%edx, %%edx\n\txor %%ecx, %%ecx\n\tdiv %%rcx", 0);
  TRY("load", "mov (%2), %%rcx", NONCANONICAL);
  TRY("store", "mov %%rcx, (%2)", 0xffff000000000000ul);
  TRY("far return",
      "mov %%rsp, %%rbx\n\tpushq $0\n\tpushq $0\n\tlretq\n8:\n\t"
      "mov %%rbx, %%rsp",
      0);
}

static void control_registers(void) {
  print("control registers\n");
  show("cr0", READ_CR(0));
  show("cr4", READ_CR(4));
  // The bit ET is fixed to one, and the reserved bits of the low half to zero.
  WRITE_CR(0, 0x80010023);
  show("cr0", READ_CR(0));
  WRITE_CR(0, 0x80010073);
  show("cr0", READ_CR(0));
  WRITE_CR(0, 0xc0010033);
  show("cr0", READ_CR(0));
  // Paging, protection, and PAE stay enabled in 64-bit mode, and NW needs CD.
  UNLESS_QEMU(WRITE_CR(0, 0x10033); WRITE_CR(0, 0x80010032);
              WRITE_CR(0, 0xa0010033); WRITE_CR(0, 0x180010033);
              WRITE_CR(4, 0x600); WRITE_CR(4, 0x2620); WRITE_CR(4, 0x1620);
              WRITE_CR(4, 0x10000000620);)
  WRITE_CR(0, CR0);
  WRITE_CR(4, 0x6bc);
  show("cr4", READ_CR(4));
  WRITE_CR(4, CR4);
  WRITE_CR(3, READ_CR(3) | 0x18);
  show("cr3", READ_CR(3) & 0xfff);
  WRITE_CR(3, READ_CR(3) & ~0x18ul);
  UNLESS_QEMU(WRITE_CR(3, READ_CR(3) | 1ul << 52);)
  WRITE_CR(8, 5);
  show("cr8", READ_CR(8));
  WRITE_CR(8, 0x10);
  WRITE_CR(8, 0);
  WRITE_CR(2, 0x123456789abcdef0);
  show("cr2", READ_CR(2));
  TRY("mov cr1", ".byte 0x0f, 0x20, 0xc8", 0);
  TRY("mov cr5", ".byte 0x0f, 0x22, 0xe8", 0);
  TRY("lmsw", "mov $0x3a, %%ecx\n\tlmsw %%cx", 0);
  show("cr0", READ_CR(0));
  TRY("fninit", "fninit", 0);
  __asm__ volatile("clts");
  show("cr0", READ_CR(0));
  WRITE_CR(0, CR0);
  // A comparison with an empty register does not report a stack fault when its
  // operand faults.
  uint16_t status;
  __asm__ volatile("fninit");
  TRY("fcom", "fcoms (%2)", NONCANONICAL);
  __asm__ volatile("fnstsw %0" : "=a"(status));
  show("status", status);
  uint32_t sum = 20;
  __asm__ volatile("cvtsi2sdl %0, %%xmm0\n\taddsd %%xmm0, %%xmm0\n\t"
                   "cvttsd2si %%xmm0, %0"
                   : "+r"(sum)::"xmm0");
  show("sum", sum);

  print("debug registers\n");
  WRITE_DR(6, 0);
  show("dr6", READ_DR(6));
  WRITE_DR(6, 0xffffffff);
  show("dr6", READ_DR(6));
  WRITE_DR(6, 0x100000000);
  WRITE_DR(7, 0);
  show("dr7", READ_DR(7));
  WRITE_DR(7, 0x100000400);
  WRITE_DR(0, 0x1234);
  show("dr0", READ_DR(0));
  WRITE_DR(0, 0);
  // DR4 is DR6 without the debugging extensions.
  WRITE_DR(4, 0);
  show("dr6", READ_DR(6));
  WRITE_CR(4, 0x628);
  WRITE_DR(4, 0);
  WRITE_CR(4, CR4);
}

static void msrs(void) {
  print("model-specific registers\n");
  show("efer", read_msr(EFER));
  TRY_MSR(EFER, 0xd01);
  show("efer", read_msr(EFER));
  // LMA is read-only, and LME fixed while paging is on.
  TRY_MSR(EFER, 0x901);
  show("efer", read_msr(EFER));
  TRY_MSR(EFER, 0xc01);
  TRY_MSR(EFER, 0xd03);
  TRY_MSR(EFER, 0x10000000d01);
  write_msr(EFER, 0xd01);
  TRY_MSR(LSTAR, NONCANONICAL);
  TRY_MSR(CSTAR, NONCANONICAL);
  TRY_MSR(FMASK, 0x100000000);
  TRY_MSR(FS_BASE, NONCANONICAL);
  TRY_MSR(KERNEL_GS_BASE, NONCANONICAL);
  TRY_MSR(PAT, 0x0007040600070402);
  TRY_MSR(PAT, 0x0007040600070405);
  show("pat", read_msr(PAT));
  write_msr(PAT, 0x0007040600070406);
  write_msr(STAR, 0x18ul << 48 | 8ul << 32);
  write_msr(LSTAR, (uint64_t)syscall_entry);
  write_msr(FMASK, 0x700);
  show("star", read_msr(STAR));
  show("fmask", read_msr(FMASK));
  UNLESS_QEMU(TRY("sysret", "mov %2, %%rcx\n\tsysretq", NONCANONICAL);)

  write_msr(FS_BASE, 0x1111);
  write_msr(GS_BASE, 0x2222);
  write_msr(KERNEL_GS_BASE, 0x3333);
  show("fs base", read_msr(FS_BASE));
  __asm__ volatile("swapgs");
  show("gs base", read_msr(GS_BASE));
  show("kernel gs base", read_msr(KERNEL_GS_BASE));
  TRY("wrfsbase", "wrfsbase %2", 0x5555);
  WRITE_CR(4, 0x10620);
  TRY("wrfsbase", "wrfsbase %2", 0x5555);
  show("fs base", read_msr(FS_BASE));
  WRITE_CR(4, CR4);
}

// The bits of an entry of a page table.
#define PRESENT 1ul
#define WRITABLE 2ul
#define USER 4ul
#define LARGE 0x80ul
#define GLOBAL 0x100ul
#define NO_EXECUTE (1ul << 63)

static void invalidate(uint64_t address) {
  __asm__ volatile("invlpg (%0)" ::"r"(address) : "memory");
}

static void map(int index, uint64_t entry) {
  pt[index] = entry;
  invalidate(WINDOW + (uint64_t)index * 4096);
}

static void load(uint64_t address) { TRY("load", "mov (%2), %%rcx", address); }

static void store(uint64_t address) { TRY("store", "movq $1, (%2)", address); }

static void call(uint64_t address) {
  TRY("call", "mov %%rsp, %%rbx\n\tcall *%2\n8:\n\tmov %%rbx, %%rsp", address);
}

static void show_flags(const char *name, uint64_t entry) {
  show(name, entry & 0xfff);
}

static void paging(void) {
  print("paging\n");
  uint64_t first = (uint64_t)pages[0], second = (uint64_t)pages[2];
  // A page that returns at its start.
  pages[0][0] = 0xc3;
  map(0, 0);
  load(WINDOW + 8);
  store(WINDOW + 8);
  // The accessed and dirty flags. Only a store that takes place sets the
  // latter.
  map(0, first | PRESENT);
  load(WINDOW);
  show_flags("entry", pt[0]);
  store(WINDOW + 16);
  show_flags("entry", pt[0]);
  map(0, first | PRESENT | WRITABLE);
  store(WINDOW + 16);
  show_flags("entry", pt[0]);
  map(0, first | PRESENT);
  TRY("lock add", "lock addq $1, (%2)", WINDOW + 16);
  // The read of a locked instruction is a write for its fault.
  UNLESS_QEMU(TRY("lock add absent", "lock addq $1, (%2)", WINDOW + 0x5000);)
  // The supervisor ignores the permission to write without CR0.WP.
  WRITE_CR(0, 0x80000033);
  store(WINDOW + 16);
  show_flags("entry", pt[0]);
  WRITE_CR(0, CR0);
  // Execute-disable, which is reserved without EFER.NXE.
  map(0, first | PRESENT | NO_EXECUTE);
  load(WINDOW);
  call(WINDOW);
  write_msr(EFER, 0x501);
  map(0, first | PRESENT | NO_EXECUTE);
  load(WINDOW);
  write_msr(EFER, 0xd01);
  // The pages of the user with SMEP and SMAP.
  map(0, first | PRESENT | WRITABLE | USER);
  load(WINDOW);
  call(WINDOW);
  WRITE_CR(4, 0x100620);
  call(WINDOW);
  WRITE_CR(4, 0x200620);
  load(WINDOW);
  TRY("stac", "stac\n\tmov (%2), %%rcx\n\tclac", WINDOW);
  WRITE_CR(4, CR4);
  // An access to two pages, of which one is missing.
  map(0, 0);
  map(1, second | PRESENT | WRITABLE);
  store(WINDOW + 4092);
  map(0, first | PRESENT | WRITABLE);
  map(1, 0);
  store(WINDOW + 4092);
  show("first part", *(uint32_t *)(pages[0] + 4092));
  // An instruction at the end of a page, whose bytes are on the first page, or
  // on both.
  pages[0][4095] = 0xc3;
  call(WINDOW + 4095);
  pages[0][4094] = 0x31;
  pages[0][4095] = 0xc0;
  call(WINDOW + 4094);
  pages[0][4093] = 0xb8;
  call(WINDOW + 4093);
  pages[2][2] = 0xc3;
  map(1, second | PRESENT);
  call(WINDOW + 4093);
  map(1, 0);
  // The permissions of a page directory, and a large page.
  uint64_t entry = pd[8];
  pd[8] = (uint64_t)pt | PRESENT | USER;
  WRITE_CR(3, READ_CR(3));
  store(WINDOW);
  load(WINDOW);
  show_flags("directory", pd[8]);
  pd[8] = entry;
  WRITE_CR(3, READ_CR(3));
  pd[9] = 0x400000 | PRESENT | WRITABLE | LARGE;
  load(WINDOW + 0x200000);
  show_flags("directory", pd[9]);
  store(WINDOW + 0x200000);
  show_flags("directory", pd[9]);
  pd[9] = 0x402000 | PRESENT | WRITABLE | LARGE;
  invalidate(WINDOW + 0x200000);
  load(WINDOW + 0x200000);
  pd[9] = 0;
  WRITE_CR(4, 0x6a0);
  map(2, first | PRESENT | GLOBAL);
  load(WINDOW + 0x2000);
  invalidate(WINDOW + 0x2000);
  WRITE_CR(4, CR4);
  TRY("invlpg", "invlpg (%2)", NONCANONICAL);
}

// The cached translations, which hold until a register that they depend on
// changes or they are invalidated.
static void cached_translations(void) {
  print("cached translations\n");
  uint64_t first = (uint64_t)pages[0], second = (uint64_t)pages[2];
  // RFLAGS.AC, and CR4.SMAP.
  map(0, first | PRESENT | WRITABLE | USER);
  WRITE_CR(4, 0x200620);
  TRY("stac", "stac\n\tmov (%2), %%rcx\n\tmovq $1, (%2)\n\tclac", WINDOW);
  load(WINDOW);
  store(WINDOW);
  WRITE_CR(4, CR4);
  load(WINDOW);
  store(WINDOW);
  WRITE_CR(4, 0x200620);
  load(WINDOW);
  store(WINDOW);
  WRITE_CR(4, CR4);
  // CR0.WP.
  map(0, first | PRESENT);
  WRITE_CR(0, 0x80000033);
  store(WINDOW + 16);
  WRITE_CR(0, CR0);
  store(WINDOW + 16);
  // A write to CR3, and one to CR4.PGE for a global page.
  map(2, second | PRESENT);
  load(WINDOW + 0x2000);
  pt[2] = 0;
  WRITE_CR(3, READ_CR(3));
  load(WINDOW + 0x2000);
  WRITE_CR(4, 0x6a0);
  map(2, second | PRESENT | GLOBAL);
  load(WINDOW + 0x2000);
  pt[2] = 0;
  WRITE_CR(4, CR4);
  load(WINDOW + 0x2000);
  // INVLPG of another address in a large page.
  pd[9] = 0x400000 | PRESENT | WRITABLE | LARGE;
  load(WINDOW + 0x201000);
  store(WINDOW + 0x201000);
  pd[9] = 0;
  invalidate(WINDOW + 0x2ff000);
  load(WINDOW + 0x201000);
  store(WINDOW + 0x201000);
  // EFER.NXE, after whose change QEMU keeps the translation.
  map(0, first | PRESENT | NO_EXECUTE);
  load(WINDOW);
  write_msr(EFER, 0x501);
  UNLESS_QEMU(load(WINDOW);)
  write_msr(EFER, 0xd01);
  map(0, 0);
}

static void lengths(void) {
  print("lengths\n");
  // Instructions of 15 and 16 bytes, with prefixes that have no effect.
  TRY("15 bytes", ".fill 14, 1, 0x2e\n\tnop", 0);
  TRY("16 bytes", ".fill 15, 1, 0x2e\n\tnop", 0);
  TRY("16 bytes", ".fill 14, 1, 0x2e\n\tud2", 0);
  TRY("16 bytes", ".fill 13, 1, 0x2e\n\tmov (%%rax,%%rax), %%eax", 0);
  // A repeated string instruction with a prefix that has no effect, and one
  // that overwrites itself with NOPs.
  uint8_t *page = pages[1];
  memset(page, 7, 32);
  TRY("rep",
      "mov %2, %%rbx\n\tmov $20, %%ecx\n\tmov $1, %%al\n\t"
      ".byte 0x48, 0xf3, 0xaa\n\tmov %%rbx, %2",
      page);
  show("last", page[19]);
  show("next", page[20]);
  // The address of a later iteration that faults.
  map(0, (uint64_t)pages[0] | PRESENT | WRITABLE);
  map(1, 0);
  TRY("rep",
      "mov %2, %%rbx\n\tmov $20, %%ecx\n\t.byte 0x48, 0xf3, 0xaa\n8:\n\t"
      "mov %%rbx, %2",
      WINDOW + 4093);
  memcpy(page, "\xf3\xaa\x90\xc3", 4);
  TRY("rep",
      "mov %2, %%rbx\n\tmov $2, %%ecx\n\tmov $0x90, %%al\n\tcall *%2\n\t"
      "mov %%rbx, %2",
      page);
  show("first", page[0]);
  show("next", page[1]);
}

static void segments(void) {
  print("segments\n");
#define LOAD_SEGMENT(name, selector)                                           \
  TRY(#name " = " #selector, "mov %%edi, %%" #name "\n\tnop", selector)
  LOAD_SEGMENT(ds, 0x43);
  LOAD_SEGMENT(ds, 0x40);
  LOAD_SEGMENT(ds, 0x50);
  LOAD_SEGMENT(ds, 0x08);
  LOAD_SEGMENT(ds, 0x1000);
  LOAD_SEGMENT(ds, 0);
  LOAD_SEGMENT(ss, 0x20);
  LOAD_SEGMENT(ss, 0x23);
  LOAD_SEGMENT(ss, 0x50);
  LOAD_SEGMENT(ss, 0);
  LOAD_SEGMENT(ss, 0x10);

  uint64_t base = (uint64_t)&tss, value;
  uint8_t zero;
#define LOAD_TASK(selector) TRY("ltr " #selector, "ltr %%di", selector)
  LOAD_TASK(0);
  LOAD_TASK(0x10);
  LOAD_TASK(0x34);
  LOAD_TASK(0x200);
  gdt[6] = (sizeof tss - 1) | (base & 0xffffff) << 16 | 0x09ul << 40 |
           (base >> 24 & 0xff) << 56;
  gdt[7] = base >> 32;
  LOAD_TASK(0x30);
  gdt[6] |= 1ul << 47;
  // A base that is not canonical, and a type in the upper half.
  UNLESS_QEMU(gdt[7] = 0x8000; LOAD_TASK(0x30); gdt[7] = 0x100ul << 32;
              LOAD_TASK(0x30); gdt[7] = base >> 32;)
  LOAD_TASK(0x30);
  show("access byte", gdt[6] >> 40 & 0xff);
  LOAD_TASK(0x30);
  __asm__ volatile("str %0" : "=r"(value));
  show("str", value);
  uint16_t task = 0;
  __asm__ volatile("str %0" : "=m"(task));
  show("str", task);
  task = 0x10;
  TRY("ltr memory", "ltrw (%2)", &task);
  TRY("reserved segment", ".byte 0x8c, 0xf0", 0);
  TRY("lldt 0", "lldt %%di", 0);
  TRY("lldt 0x10", "lldt %%di", 0x10);
  LOAD_SEGMENT(ds, 0x17);
  __asm__ volatile("sldt %0" : "=r"(value));
  show("sldt", value);
  __asm__ volatile("lar %2, %0\n\tsetz %1"
                   : "=r"(value), "=q"(zero)
                   : "r"(0x28ul));
  show("lar", value);
  show("zf", zero);
}

// Runs the program of CPL 3 between two labels on the first page of the window.
#define RUN(name, end, flags)                                                  \
  do {                                                                         \
    extern char name[], end[];                                                 \
    print(#name "\n");                                                         \
    memcpy(pages[0], name, (uint64_t)(end - name));                            \
    enter((uint64_t[]){WINDOW, 0x2b, flags, WINDOW + 0x1ff0, 0x23});           \
  } while (0)

static void user(void) {
  print("user\n");
  map(0, (uint64_t)pages[0] | PRESENT | USER);
  map(1, (uint64_t)pages[2] | PRESENT | WRITABLE | USER);
  tss.rsp[0] = (uint64_t)user_event_stack_top;
  tss.io_map = 0xffff;
  RUN(u_int, u_gate, 0x202);
  RUN(u_gate, u_int3, 2);
  RUN(u_int3, u_hlt, 2);
  RUN(u_hlt, u_cli, 2);
  RUN(u_cli, u_sti, 2);
  RUN(u_sti, u_in8, 2);
  // The privilege level of I/O, and the bitmap of the TSS.
  RUN(u_cli, u_sti, 0x3202);
  RUN(u_sti, u_in8, 0x3002);
  RUN(u_in8, u_in16, 2);
  RUN(u_in8, u_in16, 0x3002);
  tss.io_map = 104;
  memset(tss.io_bits, 0xff, sizeof tss.io_bits);
  RUN(u_in8, u_in16, 2);
  tss.io_bits[0x3f8 / 8] = 0x40;
  RUN(u_in8, u_in16, 2);
  RUN(u_in16, u_out8, 2);
  RUN(u_out8, u_in_immediate, 2);
  RUN(u_in_immediate, u_in_wide, 2);
  RUN(u_in_immediate, u_in_wide, 0x3002);
  // An access of 32 bits, which needs the permission of four ports.
  RUN(u_in_wide, u_rdmsr, 2);
  tss.io_bits[0x3f8 / 8] = 0x20;
  RUN(u_in16, u_out8, 2);
  tss.io_map = 0xffff;

  RUN(u_rdmsr, u_wrmsr, 2);
  RUN(u_wrmsr, u_cr, 2);
  RUN(u_cr, u_dr, 2);
  RUN(u_dr, u_lgdt, 2);
  RUN(u_lgdt, u_ltr, 2);
  RUN(u_ltr, u_str, 2);
  RUN(u_str, u_invlpg, 2);
  RUN(u_invlpg, u_swapgs, 2);
  RUN(u_swapgs, u_sysret, 2);
  RUN(u_sysret, u_wbinvd, 2);
  RUN(u_wbinvd, u_clts, 2);
  RUN(u_clts, u_read, 2);
  RUN(u_read, u_write, 2);
  RUN(u_write, u_fetch, 2);
  RUN(u_fetch, u_canonical, 2);
  RUN(u_canonical, u_popf, 2);
  RUN(u_popf, u_iret, 2);
  RUN(u_popf, u_iret, 0x3002);
  RUN(u_iret, u_iret0, 2);
  RUN(u_iret0, u_syscall, 2);
  RUN(u_syscall, u_misaligned, 0x602);
  RUN(u_misaligned, u_segments, 0x40002);
  WRITE_CR(0, 0x80050033);
  RUN(u_misaligned, u_segments, 0x40002);
  RUN(u_misaligned, u_segments, 2);
  WRITE_CR(0, CR0);
  // The return to CPL 3 clears the segments of the supervisor.
  __asm__ volatile("mov %0, %%ds\n\tmov %1, %%fs" ::"r"(0x10), "r"(0x23));
  RUN(u_segments, u_read_window, 2);
}

static void interrupt_return(void) {
  print("interrupt return\n");
  static const uint64_t frames[][5] = {
      {WINDOW, 0, 2, 0, 0x23},          {WINDOW, 0x23, 2, 0, 0x23},
      {WINDOW, 0x29, 2, 0, 0x23},       {WINDOW, 0x5b, 2, 0, 0x23},
      {WINDOW, 0x58, 2, 0, 0x10},       {WINDOW, 0x2003, 2, 0, 0x23},
      {WINDOW, 0x2b, 2, 0, 0x10},       {WINDOW, 0x2b, 2, 0, 0},
      {WINDOW, 0x2b, 2, 0, 0x2b},       {WINDOW, 0x2b, 2, 0, 0x43},
      {NONCANONICAL, 0x2b, 2, 0, 0x23}, {WINDOW, 0x0b, 2, 0, 0x23},
      {WINDOW, 0x4b, 2, 0, 0x23}};
  // The code at the end of the last program faults at CPL 3.
  for (unsigned i = 0; i < sizeof frames / sizeof *frames; ++i) {
    print("frame ");
    hex(i);
    put('\n');
    code_start = (uint64_t)enter_iret;
    resume = (uint64_t)leave;
    pages[0][0] = 0x0f;
    pages[0][1] = 0x0b;
    enter(frames[i]);
  }
  TRY("nested task",
      "mov %%rsp, %%rbx\n\tpushfq\n\torq $0x4000, (%%rsp)\n\tpopfq\n\t"
      "iretq\n8:\n\tmov %%rbx, %%rsp\n\tpushfq\n\t"
      "andq $~0x4000, (%%rsp)\n\tpopfq",
      0);
  // A return to the same privilege, with all flags and a null SS.
  uint64_t flags, ss;
  __asm__ volatile("mov %%rsp, %%rbx\n\tpushq $0\n\tpush %%rbx\n\t"
                   "pushq $0x203602\n\tpushq $8\n\tlea 1f(%%rip), %%rcx\n\t"
                   "push %%rcx\n\tiretq\n1:\n\tpushfq\n\tpop %0\n\t"
                   "pushq $2\n\tpopfq\n\tmov %%ss, %1\n\tmov %2, %%ss"
                   : "=&r"(flags), "=&r"(ss)
                   : "r"(0x10)
                   : "rbx", "rcx", "memory", "cc");
  show("flags", flags);
  show("ss", ss);
}

// Sets the gate of a vector, whose code segment is that of the supervisor.
static void gate(int vector, uint64_t access, uint64_t ist) {
  uint64_t address = (uint64_t)vectors + (uint64_t)vector * 16;
  idt[vector][0] = (address & 0xffff) | 8ul << 16 | ist << 32 | access << 40 |
                   (address >> 16 & 0xffff) << 48;
  idt[vector][1] = address >> 32;
}

static void set_idt_limit(uint16_t limit) {
  struct table_register idtr = {limit, (uint64_t)idt};
  __asm__ volatile("lidt %0" ::"m"(idtr));
}

#define PRESENT_GATE 0x8e
#define TRAP_GATE 0x8f
#define ABSENT_GATE 0x0e

static void delivery(void) {
  print("delivery\n");
  tss.ist[0] = (uint64_t)ist_stack_top;
  gate(6, PRESENT_GATE, 1);
  TRY("IST", "ud2", 0);
  gate(6, TRAP_GATE, 0);
  TRY("trap gate", "sti\n\tnop\n\tud2\n8:\n\tcli", 0);
  gate(6, PRESENT_GATE, 0);
  TRY("interrupt gate", "sti\n\tnop\n\tud2\n8:\n\tcli", 0);

  // Exceptions of the delivery of an exception, which has a double fault for
  // two contributory exceptions.
  gate(8, PRESENT_GATE, 1);
  gate(6, ABSENT_GATE, 0);
  TRY("absent gate", "ud2", 0);
  gate(13, ABSENT_GATE, 0);
  TRY("absent gate of #GP", "mov (%2), %%rcx", NONCANONICAL);
  gate(13, PRESENT_GATE, 0);
  gate(14, ABSENT_GATE, 0);
  TRY("absent gate of #PF", "mov (%2), %%rcx", WINDOW + 0x5000);
  gate(14, PRESENT_GATE, 0);
  gate(6, 0x85, 0);
  TRY("wrong type", "ud2", 0);
  gate(6, PRESENT_GATE, 0);
  uint64_t entry = idt[6][0] & ~0xffff0000ul;
  idt[6][0] = entry | 0x10ul << 16;
  TRY("data segment", "ud2", 0);
  idt[6][0] = entry;
  TRY("null segment", "ud2", 0);
  idt[6][0] = entry | 0x58ul << 16;
  TRY("absent segment", "ud2", 0);
  gate(6, PRESENT_GATE, 0);
  idt[6][1] |= 1ul << 40;
  TRY("upper half", "ud2", 0);
  gate(6, PRESENT_GATE, 0);
  gate(0x90, ABSENT_GATE, 0);
  TRY("absent gate of int", "int $0x90", 0);
  set_idt_limit(0x8f * 16 - 1);
  TRY("limit", "int $0x90", 0);
  set_idt_limit(sizeof idt - 1);

  // Stacks that fault.
  tss.ist[1] = WINDOW + 0x6000;
  gate(6, PRESENT_GATE, 2);
  TRY("missing stack", "ud2", 0);
  tss.ist[1] = 0x900000000000;
  TRY("noncanonical stack", "ud2", 0);
  gate(6, PRESENT_GATE, 0);
  gate(12, PRESENT_GATE, 1);
  TRY("push",
      "mov %%rsp, %%rbx\n\tmov %2, %%rsp\n\tpush %%rax\n8:\n\t"
      "mov %%rbx, %%rsp",
      NONCANONICAL + 8);
  gate(12, PRESENT_GATE, 0);

  // ENTER checks the page of the final stack pointer.
  gate(14, PRESENT_GATE, 1);
  map(3, (uint64_t)pages[2] | PRESENT | WRITABLE);
  TRY("enter",
      "mov %%rsp, %%rbx\n\tmov %%rbp, %%rcx\n\tmov %2, %%rsp\n\t"
      "enter $0x1000, $0\n8:\n\tmov %%rcx, %%rbp\n\tmov %%rbx, %%rsp",
      WINDOW + 0x3800);
  gate(14, PRESENT_GATE, 0);
}

// Starts the timer and waits until its interrupt is pending.
static void arm(void) {
  out8(0x43, 0x30);
  out8(0x40, 1);
  out8(0x40, 0);
  do
    out8(0x20, 0x0a);
  while (!(in8(0x20) & 1));
}

static void interrupts(void) {
  print("interrupts\n");
  // The controllers deliver at the vectors 0x20 and 0x28.
  static const uint8_t commands[][2] = {
      {0x20, 0x11}, {0xa0, 0x11}, {0x21, 0x20}, {0xa1, 0x28}, {0x21, 4},
      {0xa1, 2},    {0x21, 1},    {0xa1, 1},    {0x21, 0xfe}, {0xa1, 0xff}};
  for (unsigned i = 0; i < sizeof commands / sizeof *commands; ++i)
    out8(commands[i][0], commands[i][1]);
  // STI and a load of SS block interrupts for an instruction.
  arm();
  TRY("sti", "sti\n\tnop\n\tnop\n\tcli", 0);
  arm();
  TRY("sti and ss", "sti\n\tmov %%edi, %%ss\n\tnop\n\tnop\n\tcli", 0x10);
  arm();
  TRY("popf", "pushq $0x202\n\tpopfq\n\tnop\n\tcli", 0);
  arm();
  RUN(u_int, u_gate, 0x202);
  arm();
  gate(0x20, TRAP_GATE, 1);
  TRY("IST", "sti\n\tnop\n\tnop\n\tcli", 0);
  arm();
  gate(0x20, ABSENT_GATE, 0);
  TRY("absent gate", "sti\n\tnop\n\tnop\n8:\n\tcli", 0);
  out8(0x20, 0x20);
  arm();
  gate(0x20, PRESENT_GATE, 0);
  idt[0x20][0] = (idt[0x20][0] & ~0xffff0000ul) | 0x10ul << 16;
  TRY("data segment", "sti\n\tnop\n\tnop\n8:\n\tcli", 0);
  out8(0x20, 0x20);
  gate(0x20, PRESENT_GATE, 0);
  // An interrupt ends a halt, and one between the iterations of a repeated
  // string instruction saves RF.
  arm();
  TRY("hlt", "sti\n\thlt\n\tcli", 0);
  arm();
  memset(pages[1], 0, 16);
  TRY("rep",
      "mov %2, %%rbx\n\tmov $16, %%ecx\n\txor %%eax, %%eax\n\tsti\n\t"
      "rep stosb\n\tcli\n\tmov %%rbx, %2",
      pages[1]);
  // The interrupts of the controller are all masked.
  out8(0x21, 0xff);
}

#ifdef INPUT
// Prints the characters that the serial port interrupts for, and halts in
// between.
static volatile int typed;

void handle_input(void) {
  while (in8(0x3fd) & 1) {
    print("typed ");
    put((char)in8(0x3f8));
    put('\n');
    ++typed;
  }
  out8(0x20, 0x20);
}

static void input(void) {
  // The interrupt of received data, on line 4.
  out8(0x3f9, 1);
  out8(0x21, 0xef);
  while (typed < 2)
    __asm__ volatile("sti\n\thlt\n\tcli");
}
#endif

static void strings(void) {
  print("strings\n");
  TRY("ins", "mov $0x3fd, %%edx\n\tinsb", WINDOW + 0x4000);
  map(3, (uint64_t)pages[2] | PRESENT | WRITABLE);
  map(4, 0);
  uint64_t count = 32, to = WINDOW + 0x4000 - 16, from = (uint64_t)pages[1];
  __asm__ volatile("lea 1f(%%rip), %%rax\n\tmov %%rax, %3\n\t"
                   "lea 2f(%%rip), %%rax\n\tmov %%rax, %4\n"
                   "1:\n\trep movsb\n2:"
                   : "+c"(count), "+D"(to), "+S"(from), "=m"(code_start),
                     "=m"(resume)
                   :
                   : "rax", "memory");
  show("count", count);
  show("destination", to);
}

void main(void) {
  // The vectors 3 and 0x80 are for CPL 3 as well.
  for (int i = 0; i < 256; ++i)
    gate(i, i == 3 || i == 0x80 ? 0xee : PRESENT_GATE, 0);
  set_idt_limit(sizeof idt - 1);
  out8(0x21, 0xff);
  out8(0xa1, 0xff);
  exceptions();
  control_registers();
  msrs();
  paging();
  cached_translations();
  lengths();
  segments();
  user();
  // The translations of the supervisor are not those of the user.
  map(2, (uint64_t)pages[2] | PRESENT);
  load(WINDOW + 0x2000);
  RUN(u_read_window, u_end, 2);
  interrupt_return();
  delivery();
  interrupts();
#ifdef INPUT
  input();
#endif
  strings();
  print("done\n");
}
