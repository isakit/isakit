//===- x87.c - x87 cuts of the x86-64 user-mode runtime -------------------===//
//
// Defines the operations of the x87 FPU on 80-bit values that the SDM leaves
// unpublished, with the SoftFloat library of runtime/softfloat. The SDM calls
// them with finite operands and handles NaNs, infinities, and the flag of a
// denormal operand itself. An operation rounds to the precision and with the
// rounding mode of FP87_Control, and returns its exception flags in the
// layout of FP_Exception_Flags_Type and whether it rounded the magnitude of
// its result up. When FP87_Control unmasks overflow or underflow, a result
// that overflows or is tiny has its exponent adjusted by 24576, as the x87
// FPU stores it. The transcendental operations compute with the long double
// functions of the host C library and round their values. Each definition is
// present only when the model has the cut.
//
//===----------------------------------------------------------------------===//

#include "x86_64.h"

// The platform options of SoftFloat come before its other headers.
#include "../softfloat/platform.h"

#include "../softfloat/internals.h"
#include "../softfloat/softfloat.h"

#include <fenv.h>
#include <math.h>
#include <stdbool.h>

#pragma STDC FENV_ACCESS ON

enum {
  FLAG_IE = 1,
  FLAG_ZE = 4,
  FLAG_OE = 8,
  FLAG_UE = 16,
  FLAG_PE = 32,
};

// The masks of overflow and underflow in FP87_Control.
enum { MASK_OM = 8, MASK_UM = 16 };

#define BIAS_ADJUST 24576
#define EXPONENT_BIAS 0x3fff

#define LN2 0.693147180559945309417232121458176568L

typedef unsigned __int128 uint128_t;

[[maybe_unused]] static extFloat80_t unpack(isakit_b80 x) {
  extFloat80_t r;
  r.signExp = (uint16_t)(x >> 64);
  r.signif = (uint64_t)x;
  return r;
}

[[maybe_unused]] static isakit_b80 pack(extFloat80_t x) {
  return (isakit_b80)x.signExp << 64 | x.signif;
}

[[maybe_unused]] static unsigned control(struct isakit_state *s) {
#ifdef ISAKIT_STATE_FP87_Control
  return (unsigned)s->FP87_Control;
#else
  (void)s;
  return 0x37f;
#endif
}

static const uint_fast8_t modes[] = {softfloat_round_near_even,
                                     softfloat_round_min, softfloat_round_max,
                                     softfloat_round_minMag};

// Starts an operation with the rounding mode and the precision of a control
// word, in which PC 00 selects 24 bits, 10 selects 53, and 11 selects 64.
static void begin(unsigned cw) {
  static const uint_fast8_t precisions[] = {32, 80, 64, 80};
  softfloat_exceptionFlags = 0;
  softfloat_roundingMode = modes[cw >> 10 & 3];
  extF80_roundingPrecision = precisions[cw >> 8 & 3];
}

static unsigned flags_of(unsigned f) {
  return (f & softfloat_flag_invalid ? FLAG_IE : 0) |
         (f & softfloat_flag_infinite ? FLAG_ZE : 0) |
         (f & softfloat_flag_overflow ? FLAG_OE : 0) |
         (f & softfloat_flag_underflow ? FLAG_UE : 0) |
         (f & softfloat_flag_inexact ? FLAG_PE : 0);
}

static bool same_magnitude(extFloat80_t a, extFloat80_t b) {
  return (a.signExp & 0x7fff) == (b.signExp & 0x7fff) && a.signif == b.signif;
}

[[maybe_unused]] static bool larger_magnitude(extFloat80_t a, extFloat80_t b) {
  uint16_t ea = a.signExp & 0x7fff, eb = b.signExp & 0x7fff;
  return ea != eb ? ea > eb : a.signif > b.signif;
}

static extFloat80_t zero(bool sign) {
  extFloat80_t r;
  r.signExp = (uint16_t)(sign ? 0x8000 : 0);
  r.signif = 0;
  return r;
}

// A finite value with a significand of 128 bits whose highest bit is the
// integer bit, so that the value is sig / 2^127 * 2^(exp - 0x3fff), or zero
// when sig is zero.
struct exact {
  bool sign;
  int32_t exp;
  uint128_t sig;
};

static int leading_zeros(uint128_t v) {
  uint64_t high = (uint64_t)(v >> 64);
  return high ? __builtin_clzll(high) : 64 + __builtin_clzll((uint64_t)v);
}

static void normalize(struct exact *e) {
  if (!e->sig)
    return;
  int shift = leading_zeros(e->sig);
  e->sig <<= shift;
  e->exp -= shift;
}

[[maybe_unused]] static struct exact decode(extFloat80_t x) {
  struct exact e;
  e.sign = x.signExp >> 15;
  int32_t exp = x.signExp & 0x7fff;
  e.exp = exp ? exp : 1;
  e.sig = (uint128_t)x.signif << 64;
  normalize(&e);
  return e;
}

static extFloat80_t round_exact(struct exact e, int32_t adjust) {
  return softfloat_roundPackToExtF80(e.sign, e.exp + adjust,
                                     (uint64_t)(e.sig >> 64), (uint64_t)e.sig,
                                     extF80_roundingPrecision);
}

// Rounds a nonzero exact result with the control word, with the response to
// an unmasked overflow or underflow, and returns the flags and whether the
// magnitude was rounded up, which it was when the result differs from the
// result rounded toward zero.
static extFloat80_t finish(struct exact e, unsigned cw, unsigned *flags,
                           bool *up) {
  begin(cw);
  extFloat80_t r = round_exact(e, 0);
  unsigned f = softfloat_exceptionFlags;
  bool tiny = (f & softfloat_flag_underflow) ||
              ((r.signExp & 0x7fff) == 0 && r.signif != 0);
  int32_t adjust = 0;
  if ((f & softfloat_flag_overflow) && !(cw & MASK_OM))
    adjust = -BIAS_ADJUST;
  else if (tiny && !(cw & MASK_UM))
    adjust = BIAS_ADJUST;
  if (adjust) {
    softfloat_exceptionFlags = 0;
    r = round_exact(e, adjust);
    f = (softfloat_exceptionFlags & softfloat_flag_inexact) |
        (adjust < 0 ? softfloat_flag_overflow : softfloat_flag_underflow);
  }
  uint_fast8_t mode = softfloat_roundingMode;
  softfloat_roundingMode = softfloat_round_minMag;
  extFloat80_t toward_zero = round_exact(e, adjust);
  softfloat_roundingMode = mode;
  *up = (f & softfloat_flag_inexact) && !same_magnitude(r, toward_zero);
  *flags = flags_of(f);
  return r;
}

// The exact sum of two values, whose zero result has a sign that the caller
// chooses.
[[maybe_unused]] static struct exact add_exact(struct exact a, struct exact b) {
  if (!b.sig)
    return a;
  if (!a.sig)
    return b;
  if (a.exp < b.exp || (a.exp == b.exp && a.sig < b.sig)) {
    struct exact t = a;
    a = b;
    b = t;
  }
  int32_t d = a.exp - b.exp;
  uint128_t small;
  if (d >= 128)
    small = 1;
  else if (d == 0)
    small = b.sig;
  else
    small = b.sig >> d | ((b.sig & (((uint128_t)1 << d) - 1)) != 0);
  struct exact r = {a.sign, a.exp, 0};
  if (a.sign == b.sign) {
    uint128_t sum = a.sig + small;
    if (sum < a.sig) {
      r.sig = sum >> 1 | (sum & 1) | (uint128_t)1 << 127;
      r.exp += 1;
    } else {
      r.sig = sum;
    }
  } else {
    r.sig = a.sig - small;
    normalize(&r);
  }
  return r;
}

[[maybe_unused]] static struct exact mul_exact(struct exact a, struct exact b) {
  struct exact r = {a.sign != b.sign, 0, 0};
  if (!a.sig || !b.sig)
    return r;
  r.sig = (uint128_t)(uint64_t)(a.sig >> 64) * (uint64_t)(b.sig >> 64);
  r.exp = a.exp + b.exp - EXPONENT_BIAS + 1;
  normalize(&r);
  return r;
}

// The quotient of two values, whose significands both have the integer bit
// set, from two divisions of 128 bits by 64, with the remainder as a sticky
// bit.
[[maybe_unused]] static struct exact div_exact(struct exact a, struct exact b) {
  struct exact r = {a.sign != b.sign, 0, 0};
  if (!a.sig || !b.sig)
    return r;
  uint64_t x = (uint64_t)(a.sig >> 64), y = (uint64_t)(b.sig >> 64);
  uint128_t n = (uint128_t)x << 64;
  uint128_t q1 = n / y;
  uint64_t r1 = (uint64_t)(n % y);
  uint128_t n2 = (uint128_t)r1 << 64;
  uint64_t q2 = (uint64_t)(n2 / y);
  bool sticky = n2 % y != 0;
  int32_t shift = 0;
  if (q1 >> 64) {
    sticky |= q2 & 1;
    r.sig = q1 << 63 | q2 >> 1;
    shift = 1;
  } else {
    r.sig = q1 << 64 | q2;
  }
  r.sig |= sticky;
  r.exp = a.exp - b.exp + EXPONENT_BIAS - 1 + shift;
  normalize(&r);
  return r;
}

enum operation { ADD, SUB, MUL, DIV };

// An arithmetic operation, whose exact zero result is positive except when
// rounding toward negative infinity.
[[maybe_unused]] static extFloat80_t arithmetic(enum operation op,
                                                isakit_b80 a0, isakit_b80 a1,
                                                unsigned cw, unsigned *flags,
                                                bool *up) {
  struct exact a = decode(unpack(a0)), b = decode(unpack(a1)), e;
  if (op == SUB)
    b.sign = !b.sign;
  if (op == ADD || op == SUB)
    e = add_exact(a, b);
  else if (op == MUL)
    e = mul_exact(a, b);
  else
    e = div_exact(a, b);
  if (op == DIV && !b.sig) {
    *flags = FLAG_ZE;
    *up = false;
    extFloat80_t r;
    r.signExp = (uint16_t)((e.sign ? 0x8000 : 0) | 0x7fff);
    r.signif = UINT64_C(1) << 63;
    return r;
  }
  if (!e.sig) {
    *flags = 0;
    *up = false;
    bool sign = op == MUL || op == DIV ? e.sign
                : a.sig || b.sig       ? (cw >> 10 & 3) == 1
                                       : a.sign && b.sign;
    return zero(sign);
  }
  return finish(e, cw, flags, up);
}

#define ARITHMETIC(name, op)                                                   \
  ISAKIT_CUT_##name {                                                          \
    typeof(isakit_cut_##name(s, a0, a1)) r = {};                               \
    unsigned flags;                                                            \
    bool up;                                                                   \
    r.f0 = pack(arithmetic(op, a0, a1, control(s), &flags, &up));              \
    r.f1 = up;                                                                 \
    r.f2 = flags;                                                              \
    return r;                                                                  \
  }

#ifdef ISAKIT_CUT_Emulate_FADD
ARITHMETIC(Emulate_FADD, ADD)
#endif
#ifdef ISAKIT_CUT_Emulate_FSUB
ARITHMETIC(Emulate_FSUB, SUB)
#endif
#ifdef ISAKIT_CUT_Emulate_FMUL
ARITHMETIC(Emulate_FMUL, MUL)
#endif
#ifdef ISAKIT_CUT_Emulate_FDIV
ARITHMETIC(Emulate_FDIV, DIV)
#endif

#ifdef ISAKIT_CUT_Emulate_FSUB_For_Compare
// The difference of two values, whose sign and whether it is zero order them.
ISAKIT_CUT_Emulate_FSUB_For_Compare {
  unsigned flags;
  bool up;
  extFloat80_t r = arithmetic(SUB, a0, a1, 0x37f, &flags, &up);
  (void)s;
  return pack(r);
}
#endif

#ifdef ISAKIT_CUT_Emulate_FSQRT
ISAKIT_CUT_Emulate_FSQRT {
  typeof(isakit_cut_Emulate_FSQRT(s, a0)) r = {};
  unsigned cw = control(s);
  begin(cw);
  extFloat80_t x = unpack(a0);
  extFloat80_t root = extF80_sqrt(x);
  unsigned f = softfloat_exceptionFlags;
  softfloat_roundingMode = softfloat_round_minMag;
  extFloat80_t toward_zero = extF80_sqrt(x);
  r.f0 = pack(root);
  r.f1 = (f & softfloat_flag_inexact) && !same_magnitude(root, toward_zero);
  r.f2 = flags_of(f);
  return r;
}
#endif

// The partial remainder of FPREM, whose quotient rounds toward zero, or of
// FPREM1, whose quotient rounds to nearest, with the condition codes C3 to C0
// and the exception flags. When the exponents differ by 64 or more, the
// operation reduces the exponent difference to between 32 and 63 and sets C2.
// Otherwise C2 is clear and C0, C3, and C1 hold the lowest three bits of the
// quotient. The remainder is exact whatever the precision control, and a tiny
// remainder is an underflow when FP87_Control unmasks underflow.
[[maybe_unused]] static extFloat80_t remainder_of(isakit_b80 a0, isakit_b80 a1,
                                                  bool nearest, unsigned cw,
                                                  unsigned *codes,
                                                  unsigned *flags) {
  struct exact x = decode(unpack(a0)), y = decode(unpack(a1));
  *codes = 0;
  *flags = 0;
  if (!x.sig || !y.sig)
    return unpack(a0);
  int32_t d = x.exp - y.exp;
  int32_t reduce = 0;
  bool partial = d >= 64;
  if (partial) {
    reduce = d - (32 + d % 32);
    d -= reduce;
  }
  uint64_t mx = (uint64_t)(x.sig >> 64), my = (uint64_t)(y.sig >> 64);
  uint128_t a, b;
  int32_t unit;
  if (d >= 0) {
    a = (uint128_t)mx << d;
    b = my;
    unit = y.exp + reduce;
  } else if (d >= -64) {
    a = mx;
    b = (uint128_t)my << -d;
    unit = x.exp;
  } else {
    bool up;
    return finish(x, cw | 0x300, flags, &up);
  }
  uint128_t q = a / b, rest = a % b;
  bool sign = x.sign;
  if (nearest && !partial &&
      (rest > b - rest || (rest == b - rest && (q & 1)))) {
    rest = b - rest;
    q += 1;
    sign = !sign;
  }
  if (partial)
    *codes = 4;
  else
    *codes = (unsigned)((q >> 1 & 1) << 3 | (q & 1) << 1 | (q >> 2 & 1));
  if (!rest)
    return zero(x.sign);
  // The remainder is rest units of 2^(unit - 0x3fff - 63), which is exact.
  struct exact r = {sign, unit + 64, rest};
  normalize(&r);
  bool up;
  return finish(r, cw | 0x300, flags, &up);
}

#define REMAINDER(name, nearest)                                               \
  ISAKIT_CUT_##name {                                                          \
    typeof(isakit_cut_##name(s, a0, a1)) r = {};                               \
    unsigned codes, flags;                                                     \
    r.f0 = pack(remainder_of(a0, a1, nearest, control(s), &codes, &flags));    \
    r.f1 = codes;                                                              \
    r.f2 = flags;                                                              \
    return r;                                                                  \
  }

#ifdef ISAKIT_CUT_Emulate_FPREM
REMAINDER(Emulate_FPREM, false)
#endif
#ifdef ISAKIT_CUT_Emulate_FPREM1
REMAINDER(Emulate_FPREM1, true)
#endif

#ifdef ISAKIT_CUT_Emulate_FRNDINT
// The second argument is the rounding control.
ISAKIT_CUT_Emulate_FRNDINT {
  typeof(isakit_cut_Emulate_FRNDINT(s, a0, a1)) r = {};
  (void)s;
  softfloat_exceptionFlags = 0;
  extFloat80_t x = unpack(a0);
  extFloat80_t integer = extF80_roundToInt(x, modes[a1 & 3], true);
  r.f0 = pack(integer);
  r.f1 = larger_magnitude(integer, x);
  r.f2 = flags_of(softfloat_exceptionFlags);
  return r;
}
#endif

#ifdef ISAKIT_CUT_Emulate_FBSTP
// The packed BCD integer of 18 digits that a value rounds to with the
// rounding control, or the packed BCD indefinite when it has more digits.
ISAKIT_CUT_Emulate_FBSTP {
  typeof(isakit_cut_Emulate_FBSTP(s, a0)) r = {};
  softfloat_exceptionFlags = 0;
  extFloat80_t x = unpack(a0);
  extFloat80_t integer =
      extF80_roundToInt(x, modes[control(s) >> 10 & 3], true);
  unsigned f = softfloat_exceptionFlags;
  int32_t exp = (integer.signExp & 0x7fff) - EXPONENT_BIAS;
  uint64_t value = 0;
  if (integer.signif && exp >= 0 && exp < 63)
    value = integer.signif >> (63 - exp);
  if ((integer.signif && exp >= 63) || value >= UINT64_C(1000000000000000000)) {
    r.f0 = (isakit_b80)0xffffc << 60;
    r.f2 = FLAG_IE;
    return r;
  }
  isakit_b80 bcd = 0;
  for (int i = 0; i < 18; ++i, value /= 10)
    bcd |= (isakit_b80)(value % 10) << (4 * i);
  r.f0 = bcd | (isakit_b80)(x.signExp >> 15) << 79;
  r.f1 = larger_magnitude(integer, x);
  r.f2 = flags_of(f);
  return r;
}
#endif

#ifdef ISAKIT_CUT_Emulate_FBLD
// The value of a packed BCD integer, whose 18 digits are exact in 64 bits.
ISAKIT_CUT_Emulate_FBLD {
  typeof(isakit_cut_Emulate_FBLD(s, a0)) r = {};
  (void)s;
  uint64_t value = 0;
  for (int i = 17; i >= 0; --i)
    value = value * 10 + (uint64_t)(a0 >> (4 * i) & 0xf);
  extFloat80_t v = i64_to_extF80((int64_t)value);
  if (a0 >> 79)
    v.signExp |= 0x8000;
  r.f0 = pack(v);
  return r;
}
#endif

#ifdef ISAKIT_CUT_FP87__Quietize_NaN
ISAKIT_CUT_FP87__Quietize_NaN {
  (void)s;
  return a0 | (isakit_b80)1 << 62;
}
#endif

[[maybe_unused]] static long double to_long_double(isakit_b80 a) {
  extFloat80_t x = unpack(a);
  int exp = x.signExp & 0x7fff;
  long double v =
      ldexpl((long double)x.signif, (exp ? exp : 1) - EXPONENT_BIAS - 63);
  return x.signExp >> 15 ? -v : v;
}

// Sets the rounding direction of the host to the rounding control of a
// control word, so that the functions of the host C library round as the
// guest asks, and returns the direction that it replaces.
[[maybe_unused]] static int host_rounding(unsigned cw) {
  static const int directions[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD,
                                   FE_TOWARDZERO};
  int saved = fegetround();
  fesetround(directions[cw >> 10 & 3]);
  return saved;
}

// Rounds a value of the host with the rounding control of the control word,
// at the precision of 64 bits that the precision control does not change for
// the transcendental operations, from the 128 leading bits of its
// significand. A value that the host computed rather than a constant is
// inexact, as the processor reports it even where the value is exact in 64
// bits, and a tiny one is an underflow.
[[maybe_unused]] static extFloat80_t from_long_double(long double v,
                                                      unsigned cw, bool inexact,
                                                      unsigned *flags,
                                                      bool *up) {
  bool sign = signbit(v);
  long double m = fabsl(v);
  *flags = 0;
  *up = false;
  if (m == 0)
    return zero(sign);
  struct exact e = {sign, 0x7fff + 1, (uint128_t)1 << 127};
  if (!isinf(m)) {
    int exponent;
    long double scaled = ldexpl(frexpl(m, &exponent), 64);
    uint64_t high = (uint64_t)scaled;
    uint64_t low = (uint64_t)ldexpl(scaled - (long double)high, 64);
    e.exp = exponent - 1 + EXPONENT_BIAS;
    e.sig = (uint128_t)high << 64 | low;
  }
  extFloat80_t r = finish(e, cw | 0x300, flags, up);
  if (inexact) {
    *flags |= FLAG_PE;
    if ((r.signExp & 0x7fff) == 0 && (cw & MASK_UM))
      *flags |= FLAG_UE;
  }
  return r;
}

// Whether the operand of a trigonometric operation is out of its range, at
// least 2^63 in magnitude, which leaves the operand unchanged.
[[maybe_unused]] static bool out_of_range(isakit_b80 a) {
  return (unpack(a).signExp & 0x7fff) >= EXPONENT_BIAS + 63;
}

#define UNARY(name, expression)                                                \
  ISAKIT_CUT_##name {                                                          \
    typeof(isakit_cut_##name(s, a0)) r = {};                                   \
    unsigned flags;                                                            \
    bool up;                                                                   \
    long double x = to_long_double(a0);                                        \
    int saved = host_rounding(control(s));                                     \
    long double v = expression;                                                \
    fesetround(saved);                                                         \
    r.f0 = pack(from_long_double(v, control(s), true, &flags, &up));           \
    r.f1 = up;                                                                 \
    r.f2 = flags;                                                              \
    return r;                                                                  \
  }

#define BINARY(name, expression)                                               \
  ISAKIT_CUT_##name {                                                          \
    typeof(isakit_cut_##name(s, a0, a1)) r = {};                               \
    unsigned flags;                                                            \
    bool up;                                                                   \
    long double x = to_long_double(a0), y = to_long_double(a1);                \
    int saved = host_rounding(control(s));                                     \
    long double v = expression;                                                \
    fesetround(saved);                                                         \
    r.f0 = pack(from_long_double(v, control(s), true, &flags, &up));           \
    r.f1 = up;                                                                 \
    r.f2 = flags;                                                              \
    return r;                                                                  \
  }

#define TRIGONOMETRIC(name, expression)                                        \
  ISAKIT_CUT_##name {                                                          \
    typeof(isakit_cut_##name(s, a0)) r = {};                                   \
    if (out_of_range(a0)) {                                                    \
      r.f0 = a0;                                                               \
      r.f2 = 1;                                                                \
      return r;                                                                \
    }                                                                          \
    unsigned flags;                                                            \
    bool up;                                                                   \
    long double x = to_long_double(a0);                                        \
    int saved = host_rounding(control(s));                                     \
    long double v = expression;                                                \
    fesetround(saved);                                                         \
    r.f0 = pack(from_long_double(v, control(s), true, &flags, &up));           \
    r.f1 = up;                                                                 \
    r.f3 = flags;                                                              \
    return r;                                                                  \
  }

// FPATAN, FYL2X, and FYL2XP1 take ST(0) as x and ST(1) as y.
#ifdef ISAKIT_CUT_Emulate_F2XM1
UNARY(Emulate_F2XM1, expm1l(x *LN2))
#endif
#ifdef ISAKIT_CUT_Emulate_FYL2X
BINARY(Emulate_FYL2X, y *log2l(x))
#endif
#ifdef ISAKIT_CUT_Emulate_FYL2XP1
BINARY(Emulate_FYL2XP1, y *log1pl(x) / LN2)
#endif
#ifdef ISAKIT_CUT_Emulate_FPATAN
BINARY(Emulate_FPATAN, atan2l(y, x))
#endif
#ifdef ISAKIT_CUT_Emulate_FSIN
TRIGONOMETRIC(Emulate_FSIN, sinl(x))
#endif
#ifdef ISAKIT_CUT_Emulate_FCOS
TRIGONOMETRIC(Emulate_FCOS, cosl(x))
#endif

// The results of FSINCOS are the cosine and the sine, and those of FPTAN are
// one, which is exact, and the tangent, in the order that the SDM pushes
// them. Whether the operation rounded up is that of the result that up
// names.
#define TRIGONOMETRIC2(name, first, exact, second, up)                         \
  ISAKIT_CUT_##name {                                                          \
    typeof(isakit_cut_##name(s, a0)) r = {};                                   \
    if (out_of_range(a0)) {                                                    \
      r.f0 = a0;                                                               \
      r.f1 = a0;                                                               \
      r.f3 = 1;                                                                \
      return r;                                                                \
    }                                                                          \
    unsigned flags1, flags2;                                                   \
    bool up1, up2;                                                             \
    long double x = to_long_double(a0);                                        \
    int saved = host_rounding(control(s));                                     \
    long double v1 = first, v2 = second;                                       \
    fesetround(saved);                                                         \
    r.f0 = pack(from_long_double(v1, control(s), !exact, &flags1, &up1));      \
    r.f1 = pack(from_long_double(v2, control(s), true, &flags2, &up2));        \
    r.f2 = up;                                                                 \
    r.f4 = flags1 | flags2;                                                    \
    return r;                                                                  \
  }

#ifdef ISAKIT_CUT_Emulate_FSINCOS
TRIGONOMETRIC2(Emulate_FSINCOS, cosl(x), false, sinl(x), up1)
#endif
#ifdef ISAKIT_CUT_Emulate_FPTAN
TRIGONOMETRIC2(Emulate_FPTAN, 1.0L, true, tanl(x), up2)
#endif
