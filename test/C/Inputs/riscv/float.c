// A freestanding program for the floating-point instructions of RV64GC in
// user mode. Each line holds a hash of the results and exception flags of one
// instruction over pairs or triples of special and ordinary operands, in
// every rounding mode, so that the output of two harts agrees exactly when
// their results do. With an argument it also prints every result.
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

static void put_num(i64 v) {
  char digits[24];
  int n = 0;
  u64 u = v < 0 ? -(u64)v : (u64)v;
  do
    digits[n++] = (char)('0' + u % 10);
  while (u /= 10);
  if (v < 0)
    put("-");
  char text[24];
  int i = 0;
  while (n)
    text[i++] = digits[--n];
  text[i] = 0;
  put(text);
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
    put_num((i64)flags);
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

static void set_rounding(u64 mode) { asm volatile("fsrm %0" ::"r"(mode)); }

static const u64 doubles[] = {
    0x0000000000000000, 0x8000000000000000, 0x3ff0000000000000,
    0xc004000000000000, 0x3fb999999999999a, 0x7fefffffffffffff,
    0x0000000000000001, 0x000fffffffffffff, 0x7ff0000000000000,
    0xfff0000000000000, 0x7ff8000000000000, 0x7ff4000000000000,
    0x4008000000000000, 0x41dfffffffc00000, 0xc3e0000000000001,
    0x43f0000000000000,
};

static const u64 singles[] = {
    0x00000000, 0x80000000, 0x3f800000, 0xc0200000, 0x3dcccccd, 0x7f7fffff,
    0x00000001, 0x007fffff, 0x7f800000, 0xff800000, 0x7fc00000, 0x7fa00000,
    0x40400000, 0x4effffff, 0xdf000001, 0x5f800000,
};

static const u64 integers[] = {
    0, 1, (u64)-1, 3, 0x7fffffff, 0x80000000, 0xffffffff, 0x123456789abcdef,
    0x7fffffffffffffff, 0x8000000000000000, 0x20000001, 0xfffffffffffff801,
};

#define COUNT(array) (int)(sizeof(array) / sizeof(array[0]))

// The operands of single-precision instructions are NaN-boxed.
#define D_IN "fmv.d.x ft0, %1\n\tfmv.d.x ft1, %2\n\tfmv.d.x ft2, %3\n\t"
#define S_IN "fmv.w.x ft0, %1\n\tfmv.w.x ft1, %2\n\tfmv.w.x ft2, %3\n\t"
#define CLOBBERS "ft0", "ft1", "ft2", "ft3"

#define FF(name, in, insn, out)                                                \
  static u64 name(u64 a, u64 b, u64 c) {                                       \
    u64 r;                                                                     \
    asm volatile(in insn "\n\t" out                                            \
                 : "=r"(r)                                                     \
                 : "r"(a), "r"(b), "r"(c)                                      \
                 : CLOBBERS);                                                  \
    return r;                                                                  \
  }

// Results are read as 64 bits, with the NaN-boxing of single-precision ones.
#define F_OUT "fmv.x.d %0, ft3"
#define X_OUT ""

// The instructions with a rounding mode, once with the dynamic mode and once
// with each static mode.
#define ROUNDED(name, in, insn, operands, out)                                 \
  FF(name##_dyn, in, insn " " operands, out)                                   \
  FF(name##_rne, in, insn " " operands ", rne", out)                           \
  FF(name##_rtz, in, insn " " operands ", rtz", out)                           \
  FF(name##_rdn, in, insn " " operands ", rdn", out)                           \
  FF(name##_rup, in, insn " " operands ", rup", out)                           \
  FF(name##_rmm, in, insn " " operands ", rmm", out)                           \
  static u64 (*const name[])(u64, u64, u64) = {                                \
      name##_dyn, name##_rne, name##_rtz, name##_rdn, name##_rup, name##_rmm};

#define BINARY_FF "ft3, ft0, ft1"
#define UNARY_FF "ft3, ft0"
#define TERNARY_FF "ft3, ft0, ft1, ft2"
#define UNARY_XF "%0, ft0"
#define UNARY_FX "ft3, %1"

ROUNDED(fadd_d, D_IN, "fadd.d", BINARY_FF, F_OUT)
ROUNDED(fsub_d, D_IN, "fsub.d", BINARY_FF, F_OUT)
ROUNDED(fmul_d, D_IN, "fmul.d", BINARY_FF, F_OUT)
ROUNDED(fdiv_d, D_IN, "fdiv.d", BINARY_FF, F_OUT)
ROUNDED(fsqrt_d, D_IN, "fsqrt.d", UNARY_FF, F_OUT)
ROUNDED(fmadd_d, D_IN, "fmadd.d", TERNARY_FF, F_OUT)
ROUNDED(fmsub_d, D_IN, "fmsub.d", TERNARY_FF, F_OUT)
ROUNDED(fnmadd_d, D_IN, "fnmadd.d", TERNARY_FF, F_OUT)
ROUNDED(fnmsub_d, D_IN, "fnmsub.d", TERNARY_FF, F_OUT)
ROUNDED(fcvt_s_d, D_IN, "fcvt.s.d", UNARY_FF, F_OUT)
ROUNDED(fcvt_w_d, D_IN, "fcvt.w.d", UNARY_XF, X_OUT)
ROUNDED(fcvt_wu_d, D_IN, "fcvt.wu.d", UNARY_XF, X_OUT)
ROUNDED(fcvt_l_d, D_IN, "fcvt.l.d", UNARY_XF, X_OUT)
ROUNDED(fcvt_lu_d, D_IN, "fcvt.lu.d", UNARY_XF, X_OUT)
ROUNDED(fcvt_d_w, "", "fcvt.d.w", UNARY_FX, F_OUT)
ROUNDED(fcvt_d_wu, "", "fcvt.d.wu", UNARY_FX, F_OUT)
ROUNDED(fcvt_d_l, "", "fcvt.d.l", UNARY_FX, F_OUT)
ROUNDED(fcvt_d_lu, "", "fcvt.d.lu", UNARY_FX, F_OUT)

ROUNDED(fadd_s, S_IN, "fadd.s", BINARY_FF, F_OUT)
ROUNDED(fsub_s, S_IN, "fsub.s", BINARY_FF, F_OUT)
ROUNDED(fmul_s, S_IN, "fmul.s", BINARY_FF, F_OUT)
ROUNDED(fdiv_s, S_IN, "fdiv.s", BINARY_FF, F_OUT)
ROUNDED(fsqrt_s, S_IN, "fsqrt.s", UNARY_FF, F_OUT)
ROUNDED(fmadd_s, S_IN, "fmadd.s", TERNARY_FF, F_OUT)
ROUNDED(fmsub_s, S_IN, "fmsub.s", TERNARY_FF, F_OUT)
ROUNDED(fnmadd_s, S_IN, "fnmadd.s", TERNARY_FF, F_OUT)
ROUNDED(fnmsub_s, S_IN, "fnmsub.s", TERNARY_FF, F_OUT)
ROUNDED(fcvt_d_s, S_IN, "fcvt.d.s", UNARY_FF, F_OUT)
ROUNDED(fcvt_w_s, S_IN, "fcvt.w.s", UNARY_XF, X_OUT)
ROUNDED(fcvt_wu_s, S_IN, "fcvt.wu.s", UNARY_XF, X_OUT)
ROUNDED(fcvt_l_s, S_IN, "fcvt.l.s", UNARY_XF, X_OUT)
ROUNDED(fcvt_lu_s, S_IN, "fcvt.lu.s", UNARY_XF, X_OUT)
ROUNDED(fcvt_s_w, "", "fcvt.s.w", UNARY_FX, F_OUT)
ROUNDED(fcvt_s_wu, "", "fcvt.s.wu", UNARY_FX, F_OUT)
ROUNDED(fcvt_s_l, "", "fcvt.s.l", UNARY_FX, F_OUT)
ROUNDED(fcvt_s_lu, "", "fcvt.s.lu", UNARY_FX, F_OUT)

FF(fmin_d, D_IN, "fmin.d " BINARY_FF, F_OUT)
FF(fmax_d, D_IN, "fmax.d " BINARY_FF, F_OUT)
FF(fsgnj_d, D_IN, "fsgnj.d " BINARY_FF, F_OUT)
FF(fsgnjn_d, D_IN, "fsgnjn.d " BINARY_FF, F_OUT)
FF(fsgnjx_d, D_IN, "fsgnjx.d " BINARY_FF, F_OUT)
FF(feq_d, D_IN, "feq.d %0, ft0, ft1", X_OUT)
FF(flt_d, D_IN, "flt.d %0, ft0, ft1", X_OUT)
FF(fle_d, D_IN, "fle.d %0, ft0, ft1", X_OUT)
FF(fclass_d, D_IN, "fclass.d " UNARY_XF, X_OUT)
FF(fmv_x_d, D_IN, "fmv.x.d " UNARY_XF, X_OUT)
FF(fmin_s, S_IN, "fmin.s " BINARY_FF, F_OUT)
FF(fmax_s, S_IN, "fmax.s " BINARY_FF, F_OUT)
FF(fsgnj_s, S_IN, "fsgnj.s " BINARY_FF, F_OUT)
FF(fsgnjn_s, S_IN, "fsgnjn.s " BINARY_FF, F_OUT)
FF(fsgnjx_s, S_IN, "fsgnjx.s " BINARY_FF, F_OUT)
FF(feq_s, S_IN, "feq.s %0, ft0, ft1", X_OUT)
FF(flt_s, S_IN, "flt.s %0, ft0, ft1", X_OUT)
FF(fle_s, S_IN, "fle.s %0, ft0, ft1", X_OUT)
FF(fclass_s, S_IN, "fclass.s " UNARY_XF, X_OUT)
FF(fmv_x_w, S_IN, "fmv.x.w " UNARY_XF, X_OUT)

typedef u64 (*operation)(u64, u64, u64);

// Runs an instruction on every operand tuple of `values`, once for each
// rounding mode of the instruction and, with the dynamic mode, once for each
// mode in frm.
static void run(const char *name, const operation *modes, int count,
                const u64 *values, int n, int arity) {
  begin(name);
  for (int m = 0; m < count; ++m)
    for (int frm = 0; frm < (m == 0 ? 5 : 1); ++frm) {
      set_rounding(frm);
      for (int i = 0; i < n; ++i)
        for (int j = 0; j < (arity > 1 ? n : 1); ++j)
          for (int k = 0; k < (arity > 2 ? n : 1); ++k)
            record(modes[m](values[i], values[j], values[k]));
    }
  set_rounding(0);
  end();
}

#define RUN_ROUNDED(op, values, arity)                                         \
  run(#op, op, 6, values, COUNT(values), arity)
#define RUN(op, values, arity)                                                 \
  do {                                                                         \
    static const operation modes[] = {op};                                     \
    run(#op, modes, 1, values, COUNT(values), arity);                          \
  } while (0)

static double series(int n) {
  double sum = 0;
  for (int i = 1; i <= n; ++i)
    sum += 1.0 / ((double)i * i);
  return sum;
}

static float dot(const float *a, const float *b, int n) {
  float sum = 0;
  for (int i = 0; i < n; ++i)
    sum += a[i] * b[i];
  return sum;
}

int main(int argc, char **argv) {
  (void)argv;
  verbose = argc > 1;

  RUN_ROUNDED(fadd_d, doubles, 2);
  RUN_ROUNDED(fsub_d, doubles, 2);
  RUN_ROUNDED(fmul_d, doubles, 2);
  RUN_ROUNDED(fdiv_d, doubles, 2);
  RUN_ROUNDED(fsqrt_d, doubles, 1);
  RUN_ROUNDED(fmadd_d, doubles, 3);
  RUN_ROUNDED(fmsub_d, doubles, 3);
  RUN_ROUNDED(fnmadd_d, doubles, 3);
  RUN_ROUNDED(fnmsub_d, doubles, 3);
  RUN_ROUNDED(fcvt_s_d, doubles, 1);
  RUN_ROUNDED(fcvt_w_d, doubles, 1);
  RUN_ROUNDED(fcvt_wu_d, doubles, 1);
  RUN_ROUNDED(fcvt_l_d, doubles, 1);
  RUN_ROUNDED(fcvt_lu_d, doubles, 1);
  RUN_ROUNDED(fcvt_d_w, integers, 1);
  RUN_ROUNDED(fcvt_d_wu, integers, 1);
  RUN_ROUNDED(fcvt_d_l, integers, 1);
  RUN_ROUNDED(fcvt_d_lu, integers, 1);
  RUN(fmin_d, doubles, 2);
  RUN(fmax_d, doubles, 2);
  RUN(fsgnj_d, doubles, 2);
  RUN(fsgnjn_d, doubles, 2);
  RUN(fsgnjx_d, doubles, 2);
  RUN(feq_d, doubles, 2);
  RUN(flt_d, doubles, 2);
  RUN(fle_d, doubles, 2);
  RUN(fclass_d, doubles, 1);
  RUN(fmv_x_d, doubles, 1);

  RUN_ROUNDED(fadd_s, singles, 2);
  RUN_ROUNDED(fsub_s, singles, 2);
  RUN_ROUNDED(fmul_s, singles, 2);
  RUN_ROUNDED(fdiv_s, singles, 2);
  RUN_ROUNDED(fsqrt_s, singles, 1);
  RUN_ROUNDED(fmadd_s, singles, 3);
  RUN_ROUNDED(fmsub_s, singles, 3);
  RUN_ROUNDED(fnmadd_s, singles, 3);
  RUN_ROUNDED(fnmsub_s, singles, 3);
  RUN_ROUNDED(fcvt_d_s, singles, 1);
  RUN_ROUNDED(fcvt_w_s, singles, 1);
  RUN_ROUNDED(fcvt_wu_s, singles, 1);
  RUN_ROUNDED(fcvt_l_s, singles, 1);
  RUN_ROUNDED(fcvt_lu_s, singles, 1);
  RUN_ROUNDED(fcvt_s_w, integers, 1);
  RUN_ROUNDED(fcvt_s_wu, integers, 1);
  RUN_ROUNDED(fcvt_s_l, integers, 1);
  RUN_ROUNDED(fcvt_s_lu, integers, 1);
  RUN(fmin_s, singles, 2);
  RUN(fmax_s, singles, 2);
  RUN(fsgnj_s, singles, 2);
  RUN(fsgnjn_s, singles, 2);
  RUN(fsgnjx_s, singles, 2);
  RUN(feq_s, singles, 2);
  RUN(flt_s, singles, 2);
  RUN(fle_s, singles, 2);
  RUN(fclass_s, singles, 1);
  RUN(fmv_x_w, singles, 1);

  // A single-precision value in a register that is not NaN-boxed reads as
  // the canonical NaN.
  u64 unboxed;
  asm volatile("fmv.d.x ft0, %1\n\tfadd.s ft1, ft0, ft0\n\tfmv.x.d %0, ft1"
               : "=r"(unboxed)
               : "r"(0x000000003f800000UL)
               : "ft0", "ft1");
  put("unboxed ");
  put_hex(unboxed);
  put("\n");

  // The accrued flags, the rounding mode, and fcsr, which holds both.
  u64 fcsr, frm, fflags;
  asm volatile("fsrm %0" ::"r"(3UL));
  asm volatile("csrs fflags, %0" ::"r"(0x15UL));
  asm volatile("frcsr %0" : "=r"(fcsr));
  asm volatile("frrm %0" : "=r"(frm));
  asm volatile("frflags %0" : "=r"(fflags));
  asm volatile("fscsr zero");
  put("fcsr ");
  put_num((i64)fcsr);
  put(" ");
  put_num((i64)frm);
  put(" ");
  put_num((i64)fflags);
  put("\n");

  // The compressed loads and stores of doubles, relative to a register and to
  // the stack pointer.
  double slots[3] = {1.5, -2.25, 0};
  register double *base asm("a0") = slots;
  u64 loaded, reloaded;
  asm volatile("c.fld fs0, 8(%2)\n\t"
               "c.fsd fs0, 16(%2)\n\t"
               "addi sp, sp, -16\n\t"
               "c.fsdsp fs0, 8(sp)\n\t"
               "c.fldsp fs1, 8(sp)\n\t"
               "addi sp, sp, 16\n\t"
               "fmv.x.d %0, fs0\n\t"
               "fmv.x.d %1, fs1"
               : "=&r"(loaded), "=r"(reloaded)
               : "r"(base)
               : "fs0", "fs1", "memory");
  u64 stored;
  __builtin_memcpy(&stored, &slots[2], 8);
  put("compressed ");
  put_hex(loaded);
  put(" ");
  put_hex(reloaded);
  put(" ");
  put_hex(stored);
  put("\n");

  // Code from the compiler, with loads and stores of floating-point
  // registers.
  volatile int terms = 1000;
  double s = series(terms);
  float a[16], b[16];
  for (int i = 0; i < 16; ++i) {
    a[i] = (float)i * 0.5f;
    b[i] = 1.0f / (float)(i + 1);
  }
  float d = dot(a, b, 16);
  u64 bits;
  __builtin_memcpy(&bits, &s, 8);
  put("series ");
  put_hex(bits);
  put(" ");
  put_num((i64)(s * 1e9));
  put("\n");
  unsigned word;
  __builtin_memcpy(&word, &d, 4);
  put("dot ");
  put_hex(word);
  put(" ");
  put_num((i64)(d * 1e6f));
  put("\n");

  flush();
  return 0;
}
