//===- float.c - Floating-point cuts of the x86-64 runtime ----------------===//
//
// Defines the IEEE 754 operations on packed values that the floating-point
// library of spec/x86_64/supplement/fp.isa declares as model builtins, with
// the SoftFloat library of runtime/softfloat, which detects tininess after
// rounding as x86 does. Each operation starts with no exception flags and
// with the rounding mode of its argument. Its result is the value and the
// flags in the layout of Float_Flags_Type, which are those of SoftFloat and,
// above them, whether the result rounded to the precision of the format with
// an unbounded exponent is inexact. Each definition is present only when the
// model has the cut.
//
//===----------------------------------------------------------------------===//

#include "model.h"

#include "../softfloat/softfloat.h"

#include <stdbool.h>

enum operation { ADD, SUB, MUL, DIV };

static void begin(isakit_e_Rounding_Mode mode) {
  static const uint_fast8_t modes[] = {softfloat_round_near_even,
                                       softfloat_round_min, softfloat_round_max,
                                       softfloat_round_minMag};
  softfloat_exceptionFlags = 0;
  softfloat_roundingMode = modes[mode];
}

static int exponentBits(int n) { return n == 16 ? 5 : n == 32 ? 8 : 11; }

// A finite value of the format of n bits as an integer significand and the
// exponent of its lowest bit.
struct exact {
  uint64_t significand;
  int exponent;
  bool negative;
};

static struct exact decode(uint64_t bits, int n) {
  int e = exponentBits(n);
  int f = n - e - 1;
  int bias = (1 << (e - 1)) - 1;
  int biased = (int)((bits >> f) & ((1u << e) - 1));
  uint64_t fraction = bits & ((UINT64_C(1) << f) - 1);
  struct exact x = {fraction, 1 - bias - f, (bits >> (n - 1)) & 1};
  if (biased != 0) {
    x.significand |= UINT64_C(1) << f;
    x.exponent = biased - bias - f;
  }
  return x;
}

static int precision(int n) { return n - exponentBits(n); }

// The number of bits from the leading to the trailing one of a nonzero
// value.
static int span(unsigned __int128 v) {
  uint64_t high = (uint64_t)(v >> 64), low = (uint64_t)v;
  int lead = high ? 127 - __builtin_clzll(high) : 63 - __builtin_clzll(low);
  int trail = low ? __builtin_ctzll(low) : 64 + __builtin_ctzll(high);
  return lead - trail + 1;
}

// Whether the exact result of an operation on finite values does not fit in
// the precision of the format of n bits. The sum of two values of a format
// whose result is subnormal is exact, and a sum whose smaller operand lies
// more than 64 bits below the lowest bit of the larger one is inexact.
static bool inexactSignificand(enum operation op, int n, uint64_t x,
                               uint64_t y) {
  struct exact a = decode(x, n), b = decode(y, n);
  int p = precision(n);
  if (a.significand == 0 || b.significand == 0)
    return false;
  if (op == MUL)
    return span((unsigned __int128)a.significand * b.significand) > p;
  if (op == DIV) {
    uint64_t dividend = a.significand >> __builtin_ctzll(a.significand);
    uint64_t divisor = b.significand >> __builtin_ctzll(b.significand);
    return dividend % divisor != 0 || span(dividend / divisor) > p;
  }
  b.negative ^= op == SUB;
  if (a.exponent < b.exponent) {
    struct exact t = a;
    a = b;
    b = t;
  }
  int d = a.exponent - b.exponent;
  if (d > 64)
    return true;
  unsigned __int128 large = (unsigned __int128)a.significand << d;
  unsigned __int128 small = b.significand;
  unsigned __int128 sum = a.negative == b.negative ? large + small
                          : large > small          ? large - small
                                                   : small - large;
  return sum != 0 && span(sum) > p;
}

// The flags of the operation that just ran, whose result rounded to the
// precision of the format with an unbounded exponent is inexact when the
// result is inexact without overflow or underflow, and otherwise when the
// exact result does not fit in the precision.
static unsigned flags(bool overflowSignificand) {
  unsigned f = softfloat_exceptionFlags;
  bool significand = f & softfloat_flag_inexact;
  if (f & (softfloat_flag_overflow | softfloat_flag_underflow))
    significand = overflowSignificand;
  return f | (unsigned)significand << 5;
}

static uint64_t binary16(enum operation op, float16_t a, float16_t b) {
  float16_t (*const fs[])(float16_t, float16_t) = {f16_add, f16_sub, f16_mul,
                                                   f16_div};
  return fs[op](a, b).v;
}

static uint64_t binary32(enum operation op, float32_t a, float32_t b) {
  float32_t (*const fs[])(float32_t, float32_t) = {f32_add, f32_sub, f32_mul,
                                                   f32_div};
  return fs[op](a, b).v;
}

static uint64_t binary64(enum operation op, float64_t a, float64_t b) {
  float64_t (*const fs[])(float64_t, float64_t) = {f64_add, f64_sub, f64_mul,
                                                   f64_div};
  return fs[op](a, b).v;
}

[[maybe_unused]] static uint64_t binary(enum operation op, int n, uint64_t x,
                                        uint64_t y, isakit_e_Rounding_Mode mode,
                                        unsigned *f) {
  begin(mode);
  uint64_t r;
  if (n == 16)
    r = binary16(op, (float16_t){(uint16_t)x}, (float16_t){(uint16_t)y});
  else if (n == 32)
    r = binary32(op, (float32_t){(uint32_t)x}, (float32_t){(uint32_t)y});
  else
    r = binary64(op, (float64_t){x}, (float64_t){y});
  bool overflow = softfloat_exceptionFlags &
                      (softfloat_flag_overflow | softfloat_flag_underflow) &&
                  inexactSignificand(op, n, x, y);
  *f = flags(overflow);
  return r;
}

[[maybe_unused]] static uint64_t
squareRoot(int n, uint64_t x, isakit_e_Rounding_Mode mode, unsigned *f) {
  begin(mode);
  uint64_t r;
  if (n == 16)
    r = f16_sqrt((float16_t){(uint16_t)x}).v;
  else if (n == 32)
    r = f32_sqrt((float32_t){(uint32_t)x}).v;
  else
    r = f64_sqrt((float64_t){x}).v;
  *f = flags(false);
  return r;
}

// The fused multiply-add x * y + z, whose flag inexact_significand is that of
// inexact.
[[maybe_unused]] static uint64_t fusedMultiplyAdd(int n, uint64_t x, uint64_t y,
                                                  uint64_t z,
                                                  isakit_e_Rounding_Mode mode,
                                                  unsigned *f) {
  begin(mode);
  uint64_t r;
  if (n == 16)
    r = f16_mulAdd((float16_t){(uint16_t)x}, (float16_t){(uint16_t)y},
                   (float16_t){(uint16_t)z})
            .v;
  else if (n == 32)
    r = f32_mulAdd((float32_t){(uint32_t)x}, (float32_t){(uint32_t)y},
                   (float32_t){(uint32_t)z})
            .v;
  else
    r = f64_mulAdd((float64_t){x}, (float64_t){y}, (float64_t){z}).v;
  *f = flags(softfloat_exceptionFlags & softfloat_flag_inexact);
  return r;
}

// The conversion of a value of m bits to the format of n bits, whose exact
// result is the value itself.
[[maybe_unused]] static uint64_t
convert(int m, uint64_t x, int n, isakit_e_Rounding_Mode mode, unsigned *f) {
  begin(mode);
  uint64_t r;
  if (m == 16)
    r = n == 32 ? f16_to_f32((float16_t){(uint16_t)x}).v
                : f16_to_f64((float16_t){(uint16_t)x}).v;
  else if (m == 32)
    r = n == 16 ? f32_to_f16((float32_t){(uint32_t)x}).v
                : f32_to_f64((float32_t){(uint32_t)x}).v;
  else
    r = n == 16 ? f64_to_f16((float64_t){x}).v : f64_to_f32((float64_t){x}).v;
  struct exact a = decode(x, m);
  *f = flags(a.significand != 0 && span(a.significand) > precision(n));
  return r;
}

// The conversion of an integer of m bits to the format of n bits, whose
// exact result is the integer itself.
[[maybe_unused]] static uint64_t fromInt(int m, uint64_t x, bool isSigned,
                                         int n, isakit_e_Rounding_Mode mode,
                                         unsigned *f) {
  begin(mode);
  if (m < 64)
    x = isSigned ? (uint64_t)((int64_t)(x << (64 - m)) >> (64 - m))
                 : x & ((UINT64_C(1) << m) - 1);
  uint64_t magnitude = isSigned && (int64_t)x < 0 ? -x : x;
  uint64_t r;
  if (n == 16)
    r = isSigned ? i64_to_f16((int64_t)x).v : ui64_to_f16(x).v;
  else if (n == 32)
    r = isSigned ? i64_to_f32((int64_t)x).v : ui64_to_f32(x).v;
  else
    r = isSigned ? i64_to_f64((int64_t)x).v : ui64_to_f64(x).v;
  *f = flags(magnitude != 0 && span(magnitude) > precision(n));
  return r;
}

// The conversion of a value of n bits to an integer of m bits, which signals
// an inexact result. An integer of 16 bits is converted as one of 32 bits
// whose value out of the range of 16 bits is an invalid operation.
[[maybe_unused]] static uint64_t toInt(int n, uint64_t x, bool isSigned, int m,
                                       isakit_e_Rounding_Mode mode,
                                       unsigned *f) {
  begin(mode);
  uint_fast8_t rounding = softfloat_roundingMode;
  uint64_t r;
  if (n == 16) {
    float16_t a = {(uint16_t)x};
    r = isSigned ? (m <= 32 ? (uint32_t)f16_to_i32(a, rounding, true)
                            : (uint64_t)f16_to_i64(a, rounding, true))
                 : (m <= 32 ? f16_to_ui32(a, rounding, true)
                            : f16_to_ui64(a, rounding, true));
  } else if (n == 32) {
    float32_t a = {(uint32_t)x};
    r = isSigned ? (m <= 32 ? (uint32_t)f32_to_i32(a, rounding, true)
                            : (uint64_t)f32_to_i64(a, rounding, true))
                 : (m <= 32 ? f32_to_ui32(a, rounding, true)
                            : f32_to_ui64(a, rounding, true));
  } else {
    float64_t a = {x};
    r = isSigned ? (m <= 32 ? (uint32_t)f64_to_i32(a, rounding, true)
                            : (uint64_t)f64_to_i64(a, rounding, true))
                 : (m <= 32 ? f64_to_ui32(a, rounding, true)
                            : f64_to_ui64(a, rounding, true));
  }
  if (m == 16 && !(softfloat_exceptionFlags & softfloat_flag_invalid) &&
      (isSigned ? (int32_t)r < INT16_MIN || (int32_t)r > INT16_MAX
                : (uint32_t)r > UINT16_MAX))
    softfloat_exceptionFlags = softfloat_flag_invalid;
  *f = flags(false);
  return r;
}

#define RESULT(name, ...)                                                      \
  typeof(isakit_cut_##name(s, __VA_ARGS__)) r = {};                            \
  unsigned f;                                                                  \
  (void)s

#define BINARY(name, op, n)                                                    \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1, a2);                                                  \
    r.f0 = binary(op, n, a0, a1, a2, &f);                                      \
    r.f1 = f;                                                                  \
    return r;                                                                  \
  }

#define FMA(name, n)                                                           \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1, a2, a3);                                              \
    r.f0 = fusedMultiplyAdd(n, a0, a1, a2, a3, &f);                            \
    r.f1 = f;                                                                  \
    return r;                                                                  \
  }

#define SQRT(name, n)                                                          \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1);                                                      \
    r.f0 = squareRoot(n, a0, a1, &f);                                          \
    r.f1 = f;                                                                  \
    return r;                                                                  \
  }

#define CONVERT(name, m, n)                                                    \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1, a2);                                                  \
    r.f0 = convert(m, a0, n, a2, &f);                                          \
    r.f1 = f;                                                                  \
    return r;                                                                  \
  }

#define FROM_INT(name, m, n)                                                   \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1, a2, a3);                                              \
    r.f0 = fromInt(m, a0, a1, n, a3, &f);                                      \
    r.f1 = f;                                                                  \
    return r;                                                                  \
  }

#define TO_INT(name, n, m)                                                     \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1, a2, a3);                                              \
    r.f0 = toInt(n, a0, a1, m, a3, &f);                                        \
    r.f1 = f;                                                                  \
    return r;                                                                  \
  }

#ifdef ISAKIT_CUT_X86__Float_Add_16
BINARY(X86__Float_Add_16, ADD, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_Add_32
BINARY(X86__Float_Add_32, ADD, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_Add_64
BINARY(X86__Float_Add_64, ADD, 64)
#endif
#ifdef ISAKIT_CUT_X86__Float_Sub_16
BINARY(X86__Float_Sub_16, SUB, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_Sub_32
BINARY(X86__Float_Sub_32, SUB, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_Sub_64
BINARY(X86__Float_Sub_64, SUB, 64)
#endif
#ifdef ISAKIT_CUT_X86__Float_Mul_16
BINARY(X86__Float_Mul_16, MUL, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_Mul_32
BINARY(X86__Float_Mul_32, MUL, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_Mul_64
BINARY(X86__Float_Mul_64, MUL, 64)
#endif
#ifdef ISAKIT_CUT_X86__Float_Div_16
BINARY(X86__Float_Div_16, DIV, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_Div_32
BINARY(X86__Float_Div_32, DIV, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_Div_64
BINARY(X86__Float_Div_64, DIV, 64)
#endif

#ifdef ISAKIT_CUT_X86__Float_Fma_16
FMA(X86__Float_Fma_16, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_Fma_32
FMA(X86__Float_Fma_32, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_Fma_64
FMA(X86__Float_Fma_64, 64)
#endif

#ifdef ISAKIT_CUT_X86__Float_Sqrt_16
SQRT(X86__Float_Sqrt_16, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_Sqrt_32
SQRT(X86__Float_Sqrt_32, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_Sqrt_64
SQRT(X86__Float_Sqrt_64, 64)
#endif

#ifdef ISAKIT_CUT_X86__Float_Convert_16_32
CONVERT(X86__Float_Convert_16_32, 16, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_Convert_16_64
CONVERT(X86__Float_Convert_16_64, 16, 64)
#endif
#ifdef ISAKIT_CUT_X86__Float_Convert_32_16
CONVERT(X86__Float_Convert_32_16, 32, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_Convert_32_64
CONVERT(X86__Float_Convert_32_64, 32, 64)
#endif
#ifdef ISAKIT_CUT_X86__Float_Convert_64_16
CONVERT(X86__Float_Convert_64_16, 64, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_Convert_64_32
CONVERT(X86__Float_Convert_64_32, 64, 32)
#endif

#ifdef ISAKIT_CUT_X86__Float_From_Int_16_16
FROM_INT(X86__Float_From_Int_16_16, 16, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_From_Int_16_32
FROM_INT(X86__Float_From_Int_16_32, 16, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_From_Int_16_64
FROM_INT(X86__Float_From_Int_16_64, 16, 64)
#endif
#ifdef ISAKIT_CUT_X86__Float_From_Int_32_16
FROM_INT(X86__Float_From_Int_32_16, 32, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_From_Int_32_32
FROM_INT(X86__Float_From_Int_32_32, 32, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_From_Int_32_64
FROM_INT(X86__Float_From_Int_32_64, 32, 64)
#endif
#ifdef ISAKIT_CUT_X86__Float_From_Int_64_16
FROM_INT(X86__Float_From_Int_64_16, 64, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_From_Int_64_32
FROM_INT(X86__Float_From_Int_64_32, 64, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_From_Int_64_64
FROM_INT(X86__Float_From_Int_64_64, 64, 64)
#endif

#ifdef ISAKIT_CUT_X86__Float_To_Int_16_16
TO_INT(X86__Float_To_Int_16_16, 16, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_To_Int_16_32
TO_INT(X86__Float_To_Int_16_32, 16, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_To_Int_16_64
TO_INT(X86__Float_To_Int_16_64, 16, 64)
#endif
#ifdef ISAKIT_CUT_X86__Float_To_Int_32_16
TO_INT(X86__Float_To_Int_32_16, 32, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_To_Int_32_32
TO_INT(X86__Float_To_Int_32_32, 32, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_To_Int_32_64
TO_INT(X86__Float_To_Int_32_64, 32, 64)
#endif
#ifdef ISAKIT_CUT_X86__Float_To_Int_64_16
TO_INT(X86__Float_To_Int_64_16, 64, 16)
#endif
#ifdef ISAKIT_CUT_X86__Float_To_Int_64_32
TO_INT(X86__Float_To_Int_64_32, 64, 32)
#endif
#ifdef ISAKIT_CUT_X86__Float_To_Int_64_64
TO_INT(X86__Float_To_Int_64_64, 64, 64)
#endif

// The approximate reciprocals of RCPSS and RCP14SS and the approximate
// reciprocal square root of RSQRTSS, of normal operands, are computed in
// double precision and rounded to single precision, which is within the
// relative errors that the instructions allow. RCPSS and RSQRTSS flush a subnormal result to zero, RCPSS returns
// zero for an operand of magnitude 2^126 or more, whose reciprocal is tiny,
// and the reciprocal square root of a negative value is the QNaN indefinite.
[[maybe_unused]] static uint32_t flushed(float32_t r) {
  return (r.v & 0x7f800000) == 0 ? r.v & 0x80000000 : r.v;
}

[[maybe_unused]] static float32_t reciprocal32(uint32_t x, bool root) {
  begin(ISAKIT_Rounding_Mode_RNE);
  float64_t one = {UINT64_C(0x3ff0000000000000)};
  float64_t value = f32_to_f64((float32_t){x});
  if (root)
    value = f64_sqrt(value);
  return f64_to_f32(f64_div(one, value));
}

#ifdef ISAKIT_CUT_Emulate_RCPSS
ISAKIT_CUT_Emulate_RCPSS {
  (void)s;
  if ((a0 >> 23 & 0xff) >= 253)
    return a0 & UINT32_C(0x80000000);
  return flushed(reciprocal32((uint32_t)a0, false));
}
#endif

#ifdef ISAKIT_CUT_Emulate_RSQRTSS
ISAKIT_CUT_Emulate_RSQRTSS {
  (void)s;
  if (a0 >> 31)
    return UINT32_C(0xffc00000);
  return flushed(reciprocal32((uint32_t)a0, true));
}
#endif

#ifdef ISAKIT_CUT_Emulate_RCP14SS
ISAKIT_CUT_Emulate_RCP14SS {
  (void)s;
  return reciprocal32((uint32_t)a0, false).v;
}
#endif

#ifdef ISAKIT_CUT_Emulate_RCP14SD
ISAKIT_CUT_Emulate_RCP14SD {
  (void)s;
  begin(ISAKIT_Rounding_Mode_RNE);
  float64_t one = {UINT64_C(0x3ff0000000000000)};
  return f64_div(one, (float64_t){(uint64_t)a0}).v;
}
#endif
