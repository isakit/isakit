//===- float.c - Floating-point cuts of the RISC-V runtime ----------------===//
//
// Defines the floating-point operations that the model declares as external
// functions, with the SoftFloat library, as the C emulator of sail-riscv
// does. Each operation starts with no exception flags and with the rounding
// mode of its first argument, or round to nearest for comparisons, and its
// result is the accrued flags and the value. Each definition is present only
// when the model has the cut.
//
//===----------------------------------------------------------------------===//

#include "riscv64.h"

#include "../softfloat/softfloat.h"

static void begin(uint_fast8_t mode) {
  softfloat_exceptionFlags = 0;
  softfloat_roundingMode = mode;
}

#define RESULT(name, ...)                                                      \
  typeof(isakit_cut_##name(s, __VA_ARGS__)) r = {};                            \
  (void)s

#define BINARY(name, function, type)                                           \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1, a2);                                                  \
    begin(a0);                                                                 \
    r.f1 = function((type){a1}, (type){a2}).v;                                 \
    r.f0 = softfloat_exceptionFlags;                                           \
    return r;                                                                  \
  }

#define TERNARY(name, function, type)                                          \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1, a2, a3);                                              \
    begin(a0);                                                                 \
    r.f1 = function((type){a1}, (type){a2}, (type){a3}).v;                     \
    r.f0 = softfloat_exceptionFlags;                                           \
    return r;                                                                  \
  }

#define UNARY(name, function, type)                                            \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1);                                                      \
    begin(a0);                                                                 \
    r.f1 = function((type){a1}).v;                                             \
    r.f0 = softfloat_exceptionFlags;                                           \
    return r;                                                                  \
  }

// Conversions to integers signal inexact results.
#define TO_INTEGER(name, function, type, integer)                              \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1);                                                      \
    begin(a0);                                                                 \
    r.f1 = (integer)function((type){a1}, a0, true);                            \
    r.f0 = softfloat_exceptionFlags;                                           \
    return r;                                                                  \
  }

#define FROM_INTEGER(name, function, integer)                                  \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1);                                                      \
    begin(a0);                                                                 \
    r.f1 = function((integer)a1).v;                                            \
    r.f0 = softfloat_exceptionFlags;                                           \
    return r;                                                                  \
  }

#define COMPARE(name, function, type)                                          \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1);                                                      \
    begin(softfloat_round_near_even);                                          \
    r.f1 = function((type){a0}, (type){a1});                                   \
    r.f0 = softfloat_exceptionFlags;                                           \
    return r;                                                                  \
  }

#define ROUND(name, function, type)                                            \
  ISAKIT_CUT_##name {                                                          \
    RESULT(name, a0, a1, a2);                                                  \
    begin(a0);                                                                 \
    r.f1 = function((type){a1}, a0, a2).v;                                     \
    r.f0 = softfloat_exceptionFlags;                                           \
    return r;                                                                  \
  }

#ifdef ISAKIT_CUT_riscv_f16Add
BINARY(riscv_f16Add, f16_add, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f16Sub
BINARY(riscv_f16Sub, f16_sub, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f16Mul
BINARY(riscv_f16Mul, f16_mul, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f16Div
BINARY(riscv_f16Div, f16_div, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32Add
BINARY(riscv_f32Add, f32_add, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32Sub
BINARY(riscv_f32Sub, f32_sub, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32Mul
BINARY(riscv_f32Mul, f32_mul, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32Div
BINARY(riscv_f32Div, f32_div, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64Add
BINARY(riscv_f64Add, f64_add, float64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64Sub
BINARY(riscv_f64Sub, f64_sub, float64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64Mul
BINARY(riscv_f64Mul, f64_mul, float64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64Div
BINARY(riscv_f64Div, f64_div, float64_t)
#endif

#ifdef ISAKIT_CUT_riscv_f16MulAdd
TERNARY(riscv_f16MulAdd, f16_mulAdd, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32MulAdd
TERNARY(riscv_f32MulAdd, f32_mulAdd, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64MulAdd
TERNARY(riscv_f64MulAdd, f64_mulAdd, float64_t)
#endif

#ifdef ISAKIT_CUT_riscv_f16Sqrt
UNARY(riscv_f16Sqrt, f16_sqrt, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32Sqrt
UNARY(riscv_f32Sqrt, f32_sqrt, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64Sqrt
UNARY(riscv_f64Sqrt, f64_sqrt, float64_t)
#endif

#ifdef ISAKIT_CUT_riscv_f16ToI32
TO_INTEGER(riscv_f16ToI32, f16_to_i32, float16_t, uint32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f16ToUi32
TO_INTEGER(riscv_f16ToUi32, f16_to_ui32, float16_t, uint32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f16ToI64
TO_INTEGER(riscv_f16ToI64, f16_to_i64, float16_t, uint64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f16ToUi64
TO_INTEGER(riscv_f16ToUi64, f16_to_ui64, float16_t, uint64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32ToI32
TO_INTEGER(riscv_f32ToI32, f32_to_i32, float32_t, uint32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32ToUi32
TO_INTEGER(riscv_f32ToUi32, f32_to_ui32, float32_t, uint32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32ToI64
TO_INTEGER(riscv_f32ToI64, f32_to_i64, float32_t, uint64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32ToUi64
TO_INTEGER(riscv_f32ToUi64, f32_to_ui64, float32_t, uint64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64ToI32
TO_INTEGER(riscv_f64ToI32, f64_to_i32, float64_t, uint32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64ToUi32
TO_INTEGER(riscv_f64ToUi32, f64_to_ui32, float64_t, uint32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64ToI64
TO_INTEGER(riscv_f64ToI64, f64_to_i64, float64_t, uint64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64ToUi64
TO_INTEGER(riscv_f64ToUi64, f64_to_ui64, float64_t, uint64_t)
#endif

#ifdef ISAKIT_CUT_riscv_i32ToF16
FROM_INTEGER(riscv_i32ToF16, i32_to_f16, int32_t)
#endif
#ifdef ISAKIT_CUT_riscv_ui32ToF16
FROM_INTEGER(riscv_ui32ToF16, ui32_to_f16, uint32_t)
#endif
#ifdef ISAKIT_CUT_riscv_i64ToF16
FROM_INTEGER(riscv_i64ToF16, i64_to_f16, int64_t)
#endif
#ifdef ISAKIT_CUT_riscv_ui64ToF16
FROM_INTEGER(riscv_ui64ToF16, ui64_to_f16, uint64_t)
#endif
#ifdef ISAKIT_CUT_riscv_i32ToF32
FROM_INTEGER(riscv_i32ToF32, i32_to_f32, int32_t)
#endif
#ifdef ISAKIT_CUT_riscv_ui32ToF32
FROM_INTEGER(riscv_ui32ToF32, ui32_to_f32, uint32_t)
#endif
#ifdef ISAKIT_CUT_riscv_i64ToF32
FROM_INTEGER(riscv_i64ToF32, i64_to_f32, int64_t)
#endif
#ifdef ISAKIT_CUT_riscv_ui64ToF32
FROM_INTEGER(riscv_ui64ToF32, ui64_to_f32, uint64_t)
#endif
#ifdef ISAKIT_CUT_riscv_i32ToF64
FROM_INTEGER(riscv_i32ToF64, i32_to_f64, int32_t)
#endif
#ifdef ISAKIT_CUT_riscv_ui32ToF64
FROM_INTEGER(riscv_ui32ToF64, ui32_to_f64, uint32_t)
#endif
#ifdef ISAKIT_CUT_riscv_i64ToF64
FROM_INTEGER(riscv_i64ToF64, i64_to_f64, int64_t)
#endif
#ifdef ISAKIT_CUT_riscv_ui64ToF64
FROM_INTEGER(riscv_ui64ToF64, ui64_to_f64, uint64_t)
#endif

#ifdef ISAKIT_CUT_riscv_f16ToF32
UNARY(riscv_f16ToF32, f16_to_f32, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f16ToF64
UNARY(riscv_f16ToF64, f16_to_f64, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32ToF64
UNARY(riscv_f32ToF64, f32_to_f64, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32ToF16
UNARY(riscv_f32ToF16, f32_to_f16, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64ToF16
UNARY(riscv_f64ToF16, f64_to_f16, float64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64ToF32
UNARY(riscv_f64ToF32, f64_to_f32, float64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32ToBF16
UNARY(riscv_f32ToBF16, f32_to_bf16, float32_t)
#endif

#ifdef ISAKIT_CUT_riscv_f16Lt
COMPARE(riscv_f16Lt, f16_lt, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f16Lt_quiet
COMPARE(riscv_f16Lt_quiet, f16_lt_quiet, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f16Le
COMPARE(riscv_f16Le, f16_le, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f16Le_quiet
COMPARE(riscv_f16Le_quiet, f16_le_quiet, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f16Eq
COMPARE(riscv_f16Eq, f16_eq, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32Lt
COMPARE(riscv_f32Lt, f32_lt, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32Lt_quiet
COMPARE(riscv_f32Lt_quiet, f32_lt_quiet, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32Le
COMPARE(riscv_f32Le, f32_le, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32Le_quiet
COMPARE(riscv_f32Le_quiet, f32_le_quiet, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32Eq
COMPARE(riscv_f32Eq, f32_eq, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64Lt
COMPARE(riscv_f64Lt, f64_lt, float64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64Lt_quiet
COMPARE(riscv_f64Lt_quiet, f64_lt_quiet, float64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64Le
COMPARE(riscv_f64Le, f64_le, float64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64Le_quiet
COMPARE(riscv_f64Le_quiet, f64_le_quiet, float64_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64Eq
COMPARE(riscv_f64Eq, f64_eq, float64_t)
#endif

#ifdef ISAKIT_CUT_riscv_f16roundToInt
ROUND(riscv_f16roundToInt, f16_roundToInt, float16_t)
#endif
#ifdef ISAKIT_CUT_riscv_f32roundToInt
ROUND(riscv_f32roundToInt, f32_roundToInt, float32_t)
#endif
#ifdef ISAKIT_CUT_riscv_f64roundToInt
ROUND(riscv_f64roundToInt, f64_roundToInt, float64_t)
#endif
