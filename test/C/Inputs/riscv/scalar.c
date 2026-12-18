// A freestanding program for the scalar extensions of RVA23U64 in user mode:
// B, Zicond, Zcb, Zfa, Zfhmin, the cache-block instructions, and the hints of
// Zihintpause, Zicbop, and Zawrs. Each line holds a hash of the results of
// one instruction over pairs of special and ordinary operands, and of the
// exception flags of the floating-point ones, so that the output of two harts
// agrees exactly when their results do. With an argument it also prints every
// result.
typedef unsigned long u64;
typedef long i64;

static long sys3(long n, long a, long b, long c) {
  register long a0 asm("a0") = a;
  register long a1 asm("a1") = b;
  register long a2 asm("a2") = c;
  register long a7 asm("a7") = n;
  asm volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a7) : "memory");
  return a0;
}

void *memset(void *d, int c, u64 n) {
  unsigned char *p = d;
  while (n--)
    *p++ = (unsigned char)c;
  return d;
}

void *memcpy(void *d, const void *s, u64 n) {
  unsigned char *p = d;
  const unsigned char *q = s;
  while (n--)
    *p++ = *q++;
  return d;
}

static char buffer[1 << 20];
static int used;
static int verbose;

static void flush(void) {
  sys3(64, 1, (long)buffer, used);
  used = 0;
}

static void put(const char *s) {
  if (used > (int)sizeof(buffer) - 256)
    flush();
  while (*s)
    buffer[used++] = *s++;
}

static void put_hex(u64 v) {
  char digits[17];
  for (int i = 15; i >= 0; --i, v >>= 4)
    digits[i] = "0123456789abcdef"[v & 15];
  digits[16] = 0;
  put(digits);
}

static u64 hash;
static const char *current;

static void record(u64 result) {
  u64 flags;
  asm volatile("frflags %0\n\tfsflags zero" : "=r"(flags));
  hash = (hash ^ result) * 0x100000001b3UL;
  hash = (hash ^ (hash >> 32) ^ flags) * 0x100000001b3UL;
  hash ^= hash >> 32;
  if (verbose) {
    put(current);
    put(" ");
    put_hex(result);
    put(" ");
    put_hex(flags);
    put("\n");
  }
}

static void begin(const char *name) {
  current = name;
  hash = 0xcbf29ce484222325UL;
}

static void end(void) {
  put(current);
  put(" ");
  put_hex(hash);
  put("\n");
}

static const u64 integers[] = {
    0,
    1,
    (u64)-1,
    3,
    0x7f,
    0x80,
    0xff00,
    0x7fffffff,
    0x80000000,
    0xffffffff,
    0x100000000,
    0x123456789abcdef0,
    0x7fffffffffffffff,
    0x8000000000000000,
    0x00ff00ff00ff00ff,
    0xfffffffffffff801,
};

static const u64 doubles[] = {
    0x0000000000000000, 0x8000000000000000, 0x3ff0000000000000,
    0xc004000000000000, 0x3fb999999999999a, 0x7fefffffffffffff,
    0x0000000000000001, 0x7ff0000000000000, 0xfff0000000000000,
    0x7ff8000000000000, 0x7ff4000000000000, 0x4008000000000000,
    0x3ff8000000000000, 0xc1e0000000200000, 0x43e0000000000000,
    0x4330000000000001,
};

static const u64 singles[] = {
    0x00000000, 0x80000000, 0x3f800000, 0xc0200000, 0x3dcccccd, 0x7f7fffff,
    0x00000001, 0x7f800000, 0xff800000, 0x7fc00000, 0x7fa00000, 0x40400000,
    0x3fc00000, 0xcf000001, 0x5f000000, 0x4b000001,
};

static const u64 halves[] = {
    0x0000, 0x8000, 0x3c00, 0xc100, 0x2e66, 0x7bff, 0x0001, 0x03ff,
    0x7c00, 0xfc00, 0x7e00, 0x7d00, 0x4200, 0x3e00, 0xf801, 0x6400,
};

#define COUNT(array) (int)(sizeof(array) / sizeof(array[0]))

typedef u64 (*operation)(u64, u64);

#define XX(name, insn)                                                         \
  static u64 name(u64 a, u64 b) {                                              \
    u64 r;                                                                     \
    asm volatile(insn " %0, %1, %2" : "=r"(r) : "r"(a), "r"(b));               \
    return r;                                                                  \
  }

#define X(name, insn)                                                          \
  static u64 name(u64 a, u64 b) {                                              \
    (void)b;                                                                   \
    u64 r;                                                                     \
    asm volatile(insn " %0, %1" : "=r"(r) : "r"(a));                           \
    return r;                                                                  \
  }

#define XI(name, insn, imm)                                                    \
  static u64 name(u64 a, u64 b) {                                              \
    (void)b;                                                                   \
    u64 r;                                                                     \
    asm volatile(insn " %0, %1, " #imm : "=r"(r) : "r"(a));                    \
    return r;                                                                  \
  }

XX(add_uw, "add.uw")
XX(sh1add, "sh1add")
XX(sh2add, "sh2add")
XX(sh3add, "sh3add")
XX(sh1add_uw, "sh1add.uw")
XX(sh2add_uw, "sh2add.uw")
XX(sh3add_uw, "sh3add.uw")
XI(slli_uw_0, "slli.uw", 0)
XI(slli_uw_5, "slli.uw", 5)
XI(slli_uw_63, "slli.uw", 63)

XX(andn, "andn")
XX(orn, "orn")
XX(xnor, "xnor")
X(clz, "clz")
X(clzw, "clzw")
X(ctz, "ctz")
X(ctzw, "ctzw")
X(cpop, "cpop")
X(cpopw, "cpopw")
XX(max, "max")
XX(maxu, "maxu")
XX(min, "min")
XX(minu, "minu")
X(sext_b, "sext.b")
X(sext_h, "sext.h")
X(zext_h, "zext.h")
XX(rol, "rol")
XX(rolw, "rolw")
XX(ror, "ror")
XX(rorw, "rorw")
XI(rori_1, "rori", 1)
XI(rori_63, "rori", 63)
XI(roriw_1, "roriw", 1)
XI(roriw_31, "roriw", 31)
X(orc_b, "orc.b")
X(rev8, "rev8")

XX(bclr, "bclr")
XX(bext, "bext")
XX(binv, "binv")
XX(bset, "bset")
XI(bclri_7, "bclri", 7)
XI(bexti_31, "bexti", 31)
XI(binvi_63, "binvi", 63)
XI(bseti_32, "bseti", 32)

XX(czero_eqz, "czero.eqz")
XX(czero_nez, "czero.nez")

// The compressed instructions of Zcb take registers x8 to x15.
#define C1(name, insn)                                                         \
  static u64 name(u64 a, u64 b) {                                              \
    (void)b;                                                                   \
    register u64 r asm("a0") = a;                                              \
    asm volatile(insn " a0" : "+r"(r));                                        \
    return r;                                                                  \
  }

C1(c_zext_b, "c.zext.b")
C1(c_sext_b, "c.sext.b")
C1(c_zext_h, "c.zext.h")
C1(c_sext_h, "c.sext.h")
C1(c_zext_w, "c.zext.w")
C1(c_not, "c.not")

static u64 c_mul(u64 a, u64 b) {
  register u64 r asm("a0") = a;
  register u64 s asm("a1") = b;
  asm volatile("c.mul a0, a1" : "+r"(r) : "r"(s));
  return r;
}

// Floating-point operands move bit for bit, and single- and half-precision
// ones are NaN-boxed. Results are read as 64 bits, with their NaN-boxing.
#define FF(name, in, insn)                                                     \
  static u64 name(u64 a, u64 b) {                                              \
    u64 r;                                                                     \
    asm volatile(in "\n\t" insn "\n\tfmv.x.d %0, ft2"                          \
                 : "=r"(r)                                                     \
                 : "r"(a), "r"(b)                                              \
                 : "ft0", "ft1", "ft2");                                       \
    return r;                                                                  \
  }

#define FX(name, in, insn)                                                     \
  static u64 name(u64 a, u64 b) {                                              \
    u64 r;                                                                     \
    asm volatile(in "\n\t" insn                                                \
                 : "=r"(r)                                                     \
                 : "r"(a), "r"(b)                                              \
                 : "ft0", "ft1", "ft2");                                       \
    return r;                                                                  \
  }

#define D_IN "fmv.d.x ft0, %1\n\tfmv.d.x ft1, %2"
#define S_IN "fmv.w.x ft0, %1\n\tfmv.w.x ft1, %2"
#define H_IN "fmv.h.x ft0, %1\n\tfmv.h.x ft1, %2"

FF(fminm_d, D_IN, "fminm.d ft2, ft0, ft1")
FF(fmaxm_d, D_IN, "fmaxm.d ft2, ft0, ft1")
FX(fleq_d, D_IN, "fleq.d %0, ft0, ft1")
FX(fltq_d, D_IN, "fltq.d %0, ft0, ft1")
FF(fminm_s, S_IN, "fminm.s ft2, ft0, ft1")
FF(fmaxm_s, S_IN, "fmaxm.s ft2, ft0, ft1")
FX(fleq_s, S_IN, "fleq.s %0, ft0, ft1")
FX(fltq_s, S_IN, "fltq.s %0, ft0, ft1")
FX(fcvtmod_w_d, D_IN, "fcvtmod.w.d %0, ft0, rtz")

// The instructions with a rounding mode, once with the dynamic mode, which
// frm sets to round toward zero, and once with each static mode.
#define ROUNDED(name, in, insn, operands, out)                                 \
  out(name##_dyn, in, insn " " operands)                                       \
  out(name##_rne, in, insn " " operands ", rne")                               \
  out(name##_rtz, in, insn " " operands ", rtz")                               \
  out(name##_rdn, in, insn " " operands ", rdn")                               \
  out(name##_rup, in, insn " " operands ", rup")                               \
  out(name##_rmm, in, insn " " operands ", rmm")                               \
  static const operation name[] = {name##_dyn, name##_rne, name##_rtz,         \
                                   name##_rdn, name##_rup, name##_rmm};

ROUNDED(fround_d, D_IN, "fround.d", "ft2, ft0", FF)
ROUNDED(froundnx_d, D_IN, "froundnx.d", "ft2, ft0", FF)
ROUNDED(fround_s, S_IN, "fround.s", "ft2, ft0", FF)
ROUNDED(froundnx_s, S_IN, "froundnx.s", "ft2, ft0", FF)
ROUNDED(fcvt_h_s, S_IN, "fcvt.h.s", "ft2, ft0", FF)
ROUNDED(fcvt_h_d, D_IN, "fcvt.h.d", "ft2, ft0", FF)

FF(fcvt_s_h, H_IN, "fcvt.s.h ft2, ft0")
FF(fcvt_d_h, H_IN, "fcvt.d.h ft2, ft0")
FF(fmv_h_x, H_IN, "fmv.d ft2, ft0")
FX(fmv_x_h, H_IN, "fmv.x.h %0, ft0")

// FLI with each of its 32 constants, from the index in the rs1 field.
#define FLI_WORD(funct7, index)                                                \
  ((funct7) << 25 | 1u << 20 | (index) << 15 | 2u << 7 | 0x53)
#define FLI_CASE(funct7, index)                                                \
  case index:                                                                  \
    asm volatile(".4byte %1\n\tfmv.x.d %0, ft2"                                \
                 : "=r"(r)                                                     \
                 : "i"(FLI_WORD(funct7, index))                                \
                 : "ft2");                                                     \
    break;
#define FLI_CASES(funct7, index)                                               \
  FLI_CASE(funct7, index)                                                      \
  FLI_CASE(funct7, index + 1)                                                  \
  FLI_CASE(funct7, index + 2) FLI_CASE(funct7, index + 3)
#define FLI(name, funct7)                                                      \
  static u64 name(u64 a, u64 b) {                                              \
    (void)b;                                                                   \
    u64 r = 0;                                                                 \
    switch (a) {                                                               \
      FLI_CASES(funct7, 0)                                                     \
      FLI_CASES(funct7, 4)                                                     \
      FLI_CASES(funct7, 8)                                                     \
      FLI_CASES(funct7, 12)                                                    \
      FLI_CASES(funct7, 16)                                                    \
      FLI_CASES(funct7, 20)                                                    \
      FLI_CASES(funct7, 24)                                                    \
      FLI_CASES(funct7, 28)                                                    \
    }                                                                          \
    return r;                                                                  \
  }

FLI(fli_s, 0x78)
FLI(fli_d, 0x79)

static void run(const char *name, const operation *modes, int count,
                const u64 *values, int n, int arity) {
  begin(name);
  for (int m = 0; m < count; ++m) {
    asm volatile("fsrm %0" ::"r"(1UL));
    for (int i = 0; i < n; ++i)
      for (int j = 0; j < (arity > 1 ? n : 1); ++j)
        record(modes[m](values[i], values[j]));
  }
  asm volatile("fsrm zero");
  end();
}

#define RUN(op, values, arity)                                                 \
  do {                                                                         \
    static const operation modes[] = {op};                                     \
    run(#op, modes, 1, values, COUNT(values), arity);                          \
  } while (0)
#define RUN_ROUNDED(op, values) run(#op, op, 6, values, COUNT(values), 1)

static const u64 indices[] = {0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10,
                              11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21,
                              22, 23, 24, 25, 26, 27, 28, 29, 30, 31};

static unsigned char block[256] __attribute__((aligned(64)));

static void fill(void) {
  for (int i = 0; i < (int)sizeof(block); ++i)
    block[i] = (unsigned char)(i * 7 + 1);
}

static void record_block(void) {
  for (int i = 0; i < (int)sizeof(block); i += 8) {
    u64 word;
    __builtin_memcpy(&word, &block[i], 8);
    record(word);
  }
}

int main(int argc, char **argv) {
  (void)argv;
  verbose = argc > 1;

  RUN(add_uw, integers, 2);
  RUN(sh1add, integers, 2);
  RUN(sh2add, integers, 2);
  RUN(sh3add, integers, 2);
  RUN(sh1add_uw, integers, 2);
  RUN(sh2add_uw, integers, 2);
  RUN(sh3add_uw, integers, 2);
  RUN(slli_uw_0, integers, 1);
  RUN(slli_uw_5, integers, 1);
  RUN(slli_uw_63, integers, 1);

  RUN(andn, integers, 2);
  RUN(orn, integers, 2);
  RUN(xnor, integers, 2);
  RUN(clz, integers, 1);
  RUN(clzw, integers, 1);
  RUN(ctz, integers, 1);
  RUN(ctzw, integers, 1);
  RUN(cpop, integers, 1);
  RUN(cpopw, integers, 1);
  RUN(max, integers, 2);
  RUN(maxu, integers, 2);
  RUN(min, integers, 2);
  RUN(minu, integers, 2);
  RUN(sext_b, integers, 1);
  RUN(sext_h, integers, 1);
  RUN(zext_h, integers, 1);
  RUN(rol, integers, 2);
  RUN(rolw, integers, 2);
  RUN(ror, integers, 2);
  RUN(rorw, integers, 2);
  RUN(rori_1, integers, 1);
  RUN(rori_63, integers, 1);
  RUN(roriw_1, integers, 1);
  RUN(roriw_31, integers, 1);
  RUN(orc_b, integers, 1);
  RUN(rev8, integers, 1);

  RUN(bclr, integers, 2);
  RUN(bext, integers, 2);
  RUN(binv, integers, 2);
  RUN(bset, integers, 2);
  RUN(bclri_7, integers, 1);
  RUN(bexti_31, integers, 1);
  RUN(binvi_63, integers, 1);
  RUN(bseti_32, integers, 1);

  RUN(czero_eqz, integers, 2);
  RUN(czero_nez, integers, 2);

  RUN(c_zext_b, integers, 1);
  RUN(c_sext_b, integers, 1);
  RUN(c_zext_h, integers, 1);
  RUN(c_sext_h, integers, 1);
  RUN(c_zext_w, integers, 1);
  RUN(c_not, integers, 1);
  RUN(c_mul, integers, 2);

  // The compressed loads and stores of bytes and halfwords.
  begin("c_load_store");
  for (int i = 0; i < COUNT(integers); ++i) {
    unsigned char bytes[8];
    __builtin_memcpy(bytes, &integers[i], 8);
    register unsigned char *p asm("a1") = bytes;
    register u64 v0 asm("a0");
    register u64 v1 asm("a2");
    register u64 v2 asm("a3");
    asm volatile("c.lbu a0, 3(a1)\n\t"
                 "c.lhu a2, 2(a1)\n\t"
                 "c.lh a3, 0(a1)\n\t"
                 "c.sb a3, 1(a1)\n\t"
                 "c.sh a0, 2(a1)"
                 : "=&r"(v0), "=&r"(v1), "=&r"(v2)
                 : "r"(p)
                 : "memory");
    u64 stored;
    __builtin_memcpy(&stored, bytes, 8);
    record(v0);
    record(v1);
    record(v2);
    record(stored);
  }
  end();

  RUN(fminm_d, doubles, 2);
  RUN(fmaxm_d, doubles, 2);
  RUN(fleq_d, doubles, 2);
  RUN(fltq_d, doubles, 2);
  RUN(fminm_s, singles, 2);
  RUN(fmaxm_s, singles, 2);
  RUN(fleq_s, singles, 2);
  RUN(fltq_s, singles, 2);
  RUN(fcvtmod_w_d, doubles, 1);
  RUN_ROUNDED(fround_d, doubles);
  RUN_ROUNDED(froundnx_d, doubles);
  RUN_ROUNDED(fround_s, singles);
  RUN_ROUNDED(froundnx_s, singles);
  RUN(fli_s, indices, 1);
  RUN(fli_d, indices, 1);

  RUN_ROUNDED(fcvt_h_s, singles);
  RUN_ROUNDED(fcvt_h_d, doubles);
  RUN(fcvt_s_h, halves, 1);
  RUN(fcvt_d_h, halves, 1);
  RUN(fmv_h_x, halves, 1);
  RUN(fmv_x_h, halves, 1);

  // The half-precision loads and stores.
  begin("flh_fsh");
  for (int i = 0; i < COUNT(halves); ++i) {
    unsigned short in = (unsigned short)halves[i], out = 0;
    u64 r;
    asm volatile("flh ft0, 0(%1)\n\tfsh ft0, 0(%2)\n\tfmv.x.d %0, ft0"
                 : "=r"(r)
                 : "r"(&in), "r"(&out)
                 : "ft0", "memory");
    record(r);
    record(out);
  }
  end();

  // CBO.ZERO clears the 64-byte block that holds its address, and the other
  // cache-block instructions and the hints leave memory as it is.
  begin("cbo");
  fill();
  asm volatile("cbo.zero (%0)" ::"r"(block + 64 + 13) : "memory");
  record_block();
  fill();
  asm volatile("cbo.clean (%0)\n\tcbo.flush (%0)\n\t"
               "prefetch.i 0(%0)\n\tprefetch.r 64(%0)\n\tprefetch.w 128(%0)"
               ::"r"(block)
               : "memory");
  record_block();
  end();

  begin("hints");
  asm volatile("pause\n\twrs.nto\n\twrs.sto");
  record(1);
  end();

  flush();
  return 0;
}
