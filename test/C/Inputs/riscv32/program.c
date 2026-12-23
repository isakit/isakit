// A freestanding program for an RV32 hart in user mode. It prints a hash of the
// results of each instruction over pairs of operands, with the exception flags
// of the floating-point ones, and what the system calls of RV32 return. The
// checks that are left out with QEMU are those where it differs from Linux.
typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long long u64;

static long call(long n, long a, long b, long c, long d, long e, long f) {
  register long a0 asm("a0") = a;
  register long a1 asm("a1") = b;
  register long a2 asm("a2") = c;
  register long a3 asm("a3") = d;
  register long a4 asm("a4") = e;
  register long a5 asm("a5") = f;
  register long a7 asm("a7") = n;
  asm volatile("ecall"
               : "+r"(a0)
               : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a5), "r"(a7)
               : "memory");
  return a0;
}

void *memset(void *d, int c, unsigned long n) {
  for (u8 *p = d; n--;)
    *p++ = (u8)c;
  return d;
}

void *memcpy(void *d, const void *s, unsigned long n) {
  const u8 *q = s;
  for (u8 *p = d; n--;)
    *p++ = *q++;
  return d;
}

static void put(const char *s) {
  long n = 0;
  while (s[n])
    ++n;
  call(64, 1, (long)s, n, 0, 0, 0);
}

static void show(const char *name, u32 value) {
  char text[11];
  text[0] = ' ';
  for (int i = 0; i < 8; ++i)
    text[1 + i] = "0123456789abcdef"[value >> (28 - 4 * i) & 15];
  text[9] = '\n';
  text[10] = 0;
  put(name);
  put(text);
}

static u32 mix(u32 hash, u32 value) {
  hash = (hash ^ value) * 0x01000193;
  return hash ^ hash >> 15;
}

static const u32 integers[] = {
    0,          1,          2,          0xffffffff, 0x7fffffff, 0x80000000,
    0x80000001, 0x12345678, 0x00ff00ff, 0xfffff801, 0x7f,       0x8000,
};

static const u64 doubles[] = {
    0x0000000000000000, 0x8000000000000000, 0x3ff0000000000000,
    0xc004000000000000, 0x3fb999999999999a, 0x7fefffffffffffff,
    0x0000000000000001, 0x7ff0000000000000, 0xfff0000000000000,
    0x7ff8000000000000, 0x7ff4000000000000, 0x41dfffffffc00000,
    0xc1e0000000200000, 0x41efffffffe00000,
};

static const u32 singles[] = {
    0x00000000, 0x80000000, 0x3f800000, 0xc0200000, 0x3dcccccd,
    0x7f7fffff, 0x00000001, 0x7f800000, 0xff800000, 0x7fc00000,
    0x7fa00000, 0x4effffff, 0xcf000001, 0x4f7fffff,
};

#define COUNT(array) (sizeof(array) / sizeof(array[0]))

#define EACH(values)                                                           \
  for (unsigned i = 0; i < COUNT(values); ++i)                                 \
    for (unsigned j = 0; j < COUNT(values); ++j)

#define INTEGER(insn, operands)                                                \
  do {                                                                         \
    u32 hash = 0;                                                              \
    EACH(integers) {                                                           \
      register u32 a asm("a0") = integers[i];                                  \
      register u32 b asm("a1") = integers[j];                                  \
      register u32 r asm("a2");                                                \
      asm volatile(insn " " operands : "=r"(r), "+r"(a) : "r"(b));             \
      hash = mix(mix(hash, r), a);                                             \
    }                                                                          \
    show(insn, hash);                                                          \
  } while (0)
#define RR(insn) INTEGER(insn, "%0, %1, %2")
#define R(insn) INTEGER(insn, "%0, %1")
#define RI(insn, immediate) INTEGER(insn, "%0, %1, " #immediate)

// The operands are in memory, and the result is a register of 64 bits, with the
// boxing of a narrower value.
#define FLOAT(insn, values, load, operands)                                    \
  do {                                                                         \
    u32 hash = 0;                                                              \
    EACH(values) {                                                             \
      u64 r;                                                                   \
      u32 x = 0, flags;                                                        \
      asm volatile(load " ft0, %3\n\t" load " ft1, %4\n\tfmv.d ft2, ft0\n\t"   \
                        "fsflags zero\n\t" insn " " operands                   \
                        "\n\tfrflags %2\n\tfsd ft2, %0"                        \
                   : "=m"(r), "+r"(x), "=r"(flags)                             \
                   : "m"(values[i]), "m"(values[j])                            \
                   : "ft0", "ft1", "ft2");                                     \
      hash = mix(mix(mix(mix(hash, (u32)r), (u32)(r >> 32)), x), flags);       \
    }                                                                          \
    show(insn, hash);                                                          \
  } while (0)
#define D(insn, operands) FLOAT(insn, doubles, "fld", operands)
#define S(insn, operands) FLOAT(insn, singles, "flw", operands)

static void instructions(void) {
  RR("add");
  RR("sub");
  RR("sll");
  RR("slt");
  RR("sltu");
  RR("xor");
  RR("srl");
  RR("sra");
  RR("or");
  RR("and");
  RI("addi", -2048);
  RI("slti", -1);
  RI("sltiu", -1);
  RI("xori", 2047);
  RI("slli", 31);
  RI("srli", 31);
  RI("srai", 31);
  RR("mul");
  RR("mulh");
  RR("mulhsu");
  RR("mulhu");
  RR("div");
  RR("divu");
  RR("rem");
  RR("remu");
  RR("sh1add");
  RR("sh2add");
  RR("sh3add");
  RR("andn");
  RR("orn");
  RR("xnor");
  RR("max");
  RR("maxu");
  RR("min");
  RR("minu");
  RR("rol");
  RR("ror");
  RI("rori", 31);
  R("clz");
  R("ctz");
  R("cpop");
  R("orc.b");
  R("rev8");
  R("sext.b");
  R("sext.h");
  R("zext.h");
  RR("bclr");
  RR("bext");
  RR("binv");
  RR("bset");
  RI("bclri", 31);
  RI("bexti", 31);
  RI("binvi", 31);
  RI("bseti", 31);
  RR("czero.eqz");
  RR("czero.nez");

  D("fadd.d", "ft2, ft0, ft1");
  D("fsub.d", "ft2, ft0, ft1");
  D("fmul.d", "ft2, ft0, ft1");
  D("fdiv.d", "ft2, ft0, ft1");
  D("fsqrt.d", "ft2, ft0");
  D("fmadd.d", "ft2, ft0, ft1, ft0");
  D("fmin.d", "ft2, ft0, ft1");
  D("fmax.d", "ft2, ft0, ft1");
  D("fsgnjn.d", "ft2, ft0, ft1");
  D("feq.d", "%1, ft0, ft1");
  D("flt.d", "%1, ft0, ft1");
  D("fle.d", "%1, ft0, ft1");
  D("fclass.d", "%1, ft0");
  D("fcvt.s.d", "ft2, ft0");
  D("fcvt.w.d", "%1, ft0, rtz");
  D("fcvt.wu.d", "%1, ft0, rtz");
  D("fcvt.w.d", "%1, ft0, rmm");
  D("fcvt.wu.d", "%1, ft0, rup");
  D("fround.d", "ft2, ft0");
  D("fcvtmod.w.d", "%1, ft0, rtz");
  D("fcvt.h.d", "ft2, ft0");
  D("fmvh.x.d", "%1, ft0");
  S("fadd.s", "ft2, ft0, ft1");
  S("fsub.s", "ft2, ft0, ft1");
  S("fmul.s", "ft2, ft0, ft1");
  S("fdiv.s", "ft2, ft0, ft1");
  S("fsqrt.s", "ft2, ft0");
  S("fnmsub.s", "ft2, ft0, ft1, ft0");
  S("feq.s", "%1, ft0, ft1");
  S("flt.s", "%1, ft0, ft1");
  S("fclass.s", "%1, ft0");
  S("fcvt.d.s", "ft2, ft0");
  S("fcvt.w.s", "%1, ft0, rtz");
  S("fcvt.wu.s", "%1, ft0, rdn");
  S("fcvt.h.s", "ft2, ft0");
  S("fmv.x.w", "%1, ft0");

  u32 hash = 0;
  EACH(integers) {
    u64 r[4];
    asm volatile("fcvt.d.w ft0, %4\n\tfsd ft0, %0\n\t"
                 "fcvt.d.wu ft0, %4\n\tfsd ft0, %1\n\t"
                 "fcvt.s.wu ft0, %4\n\tfsd ft0, %2\n\t"
                 "fmvp.d.x ft0, %4, %5\n\tfsd ft0, %3"
                 : "=m"(r[0]), "=m"(r[1]), "=m"(r[2]), "=m"(r[3])
                 : "r"(integers[i]), "r"(integers[j])
                 : "ft0");
    for (int k = 0; k < 4; ++k)
      hash = mix(mix(hash, (u32)r[k]), (u32)(r[k] >> 32));
  }
  show("from integers", hash);

  // The compressed instructions that only RV32 has.
  u32 slots[4] = {0x3fc00000, 0, 0, 0};
  register u32 *base asm("a0") = slots;
  u32 returned;
  asm volatile("c.flw fs0, 0(%1)\n\tc.fsw fs0, 4(%1)\n\t"
               "addi sp, sp, -16\n\tc.fswsp fs0, 8(sp)\n\t"
               "c.flwsp fs1, 8(sp)\n\taddi sp, sp, 16\n\t"
               "fsw fs1, 8(%1)\n\t"
               "c.jal 1f\n0:\n\tj 2f\n1:\n\tla %0, 0b\n\tsub %0, ra, %0\n"
               "\tjr ra\n2:"
               : "=&r"(returned)
               : "r"(base)
               : "ra", "fs0", "fs1", "memory");
  show("c.flw", slots[1]);
  show("c.flwsp", slots[2]);
  show("c.jal", returned);

  // The atomic operations on words.
  u32 word = 5, old, failed;
  asm volatile("amoadd.w %0, %2, (%1)" : "=r"(old) : "r"(&word), "r"(-7));
  show("amoadd.w", mix(old, word));
  asm volatile("amomaxu.w %0, %2, (%1)" : "=r"(old) : "r"(&word), "r"(3));
  show("amomaxu.w", mix(mix(1, old), word));
  asm volatile("lr.w %0, (%2)\n\tsc.w %1, %3, (%2)"
               : "=&r"(old), "=&r"(failed)
               : "r"(&word), "r"(9)
               : "memory");
  show("sc.w", mix(mix(old, word), failed));

  // A 64-bit counter in two registers.
  u32 low, high, again;
  asm volatile("1:\n\trdcycleh %0\n\trdcycle %1\n\trdcycleh %2\n\t"
               "bne %0, %2, 1b"
               : "=&r"(high), "=&r"(low), "=&r"(again));
  show("cycles", (high | low) != 0);
}

// The 64-bit arguments of a system call are in two registers, the low half
// first.
#define PAIR(value) (long)(value), (long)((u64)(value) >> 32)

static char page[4096];

static void system_calls(const char *program) {
  long fd = call(56, -100, (long)program, 0, 0, 0, 0);
  show("openat", fd >= 0);
  u64 offset = 0;
  show("llseek", call(62, fd, 1, 2, (long)&offset, 0, 0));
  show("offset", (u32)offset);
  show("offset high", (u32)(offset >> 32));
  show("pread64", call(67, fd, (long)page, 4, PAIR(1), 0));
  show("read", *(u32 *)page);
  show("pread64 far", call(67, fd, (long)page, 4, PAIR(1ull << 32), 0));

  // The offset of a mapping is in pages.
  call(67, fd, (long)page, sizeof page, PAIR(4096), 0);
  u8 *mapped = (u8 *)call(222, 0, sizeof page, 1, 2, fd, 1);
  int same = 1;
  for (unsigned i = 0; i < sizeof page; ++i)
    same &= mapped[i] == (u8)page[i];
  show("mmap2", same);
  show("munmap", call(215, (long)mapped, sizeof page, 0, 0, 0, 0));
  long anonymous = call(222, 0, 8192, 3, 0x22, -1, 0);
  *(u32 *)(anonymous + 4096) = 7;
  show("anonymous", *(u32 *)anonymous + *(u32 *)(anonymous + 4096));

  struct {
    u32 mask, block, unused[5];
    unsigned short mode, unused2;
    u64 inode, size, rest[26];
  } status = {0};
  show("statx", call(291, fd, (long)"", 0x1000, 0x7ff, (long)&status, 0));
  show("regular", status.mode >> 12);
  show("size", status.size > 4096 && status.size < 1 << 20);

  // A lock with 64-bit offsets.
  struct {
    short type, whence;
    u64 start, length;
    int process;
  } lock = {0, 0, 1ull << 32, 1, 0};
  show("fcntl64", call(25, fd, 12, (long)&lock, 0, 0, 0));
  show("unlocked", lock.type);
  // A lock with 32-bit offsets.
  struct {
    short type, whence;
    int start, length, process;
  } small = {0, 0, 1, 1, 0};
  show("fcntl", call(25, fd, 5, (long)&small, 0, 0, 0));
  show("unlocked", small.type);
#ifndef QEMU
  show("long read", call(63, fd, (long)page, 0x80000000, 0, 0, 0));
#endif
  // Times that leave those of a file as they are, with padding after their
  // nanoseconds, for a descriptor and for a path.
  struct {
    long long seconds;
    int nanoseconds, padding;
  } omitted[2] = {{0, 0x3ffffffe, 0x55}, {0, 0x3ffffffe, 0x55}};
  show("futimens", call(412, fd, 0, (long)omitted, 0, 0, 0));
  show("utimensat", call(412, -100, (long)program, (long)omitted, 0, 0, 0));
  show("close", call(57, fd, 0, 0, 0, 0, 0));

  struct {
    long long seconds, nanoseconds;
  } time = {0, 0};
  show("clock_gettime64", call(403, 0, (long)&time, 0, 0, 0, 0));
  show("seconds", time.seconds > 1700000000 && time.nanoseconds < 1000000000);
  // The nanoseconds have 32 bits, and padding after them.
  struct {
    long long seconds;
    int nanoseconds, padding;
  } pause = {0, 1000, 0x55};
  show("clock_nanosleep", call(407, 1, 0, (long)&pause, 0, 0, 0));
  show("clock_gettime", call(113, 0, (long)&time, 0, 0, 0, 0));

  struct {
    const char *text;
    u32 length;
  } parts[] = {{"one ", 4}, {"two\n", 4}};
  show("writev", call(66, 1, (long)parts, 2, 0, 0, 0));
  parts[0].length = 0x80000000;
  show("long writev", call(66, 1, (long)parts, 2, 0, 0, 0));
  // More than half of the addresses below the stack.
  long large = call(222, 0, 0x60000000, 3, 0x4022, -1, 0);
  show("large", (u32)large < 0xfffff000);
  show("munmap", call(215, large, 0x60000000, 0, 0, 0, 0));
  show("beyond the end", call(215, 0xfffff000, 8192, 0, 0, 0, 0));
  u32 stack[3];
  show("sigaltstack", call(132, 0, (long)stack, 0, 0, 0, 0));
  show("disabled", stack[1]);
  u32 action[5] = {1, 1, 1, 1, 0x55};
  show("sigaction", call(134, 10, 0, (long)action, 8, 0, 0));
  show("default", action[0] | action[1] | action[2] | action[3]);
#ifndef QEMU
  show("beyond", action[4]);
#endif
  struct {
    int uptime;
    u32 loads[3], total, free, unused[4];
    unsigned short processes, pad;
    u32 high[2], unit, after[3];
  } info = {.after = {0, 0, 0x55}};
  show("sysinfo", call(179, (long)&info, 0, 0, 0, 0, 0));
  show("memory", info.unit && info.total);
  show("after", info.after[2]);
}

int main(u32 *stack) {
  u32 count = stack[0];
  char **arguments = (char **)&stack[1];
  show("arguments", count);
  put(arguments[1]);
  put("\n");
  u32 *vector = &stack[count + 2];
  while (*vector++)
    continue;
  for (; vector[0]; vector += 2) {
    if (vector[0] == 4)
      show("program header", vector[1]);
    if (vector[0] == 6)
      show("page", vector[1]);
    if (vector[0] == 16)
      show("capabilities", vector[1] & 0x112d);
  }
  instructions();
  system_calls(arguments[0]);
  return 5;
}
