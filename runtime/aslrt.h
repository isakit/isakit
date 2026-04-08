#ifndef ASLRT_H
#define ASLRT_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Bitvector values are plain uint64_t. The width is always known statically
// by the generated code and passed as an explicit argument where needed.

#define BV_MASK(n) ((n) >= 64 ? ~UINT64_C(0) : (UINT64_C(1) << (n)) - 1)

static inline uint64_t bv_get(uint64_t v, uint32_t i) {
  return (v >> i) & 1;
}

static inline uint64_t bv_set(uint64_t v, uint32_t w, uint32_t i, uint64_t b) {
  if (b)
    return (v | (UINT64_C(1) << i)) & BV_MASK(w);
  else
    return v & ~(UINT64_C(1) << i);
}

static inline uint64_t bv_slice(uint64_t v, uint32_t hi, uint32_t lo) {
  uint32_t new_len = hi - lo + 1;
  return (v >> lo) & BV_MASK(new_len);
}

static inline uint64_t bv_slice_width(uint64_t v, uint32_t lo, uint32_t width) {
  return (v >> lo) & BV_MASK(width);
}

static inline uint64_t bv_set_slice(uint64_t v, uint32_t w, uint32_t hi,
                                    uint32_t lo, uint64_t s) {
  uint32_t width = hi - lo + 1;
  uint64_t mask = BV_MASK(width) << lo;
  return ((v & ~mask) | ((s << lo) & mask)) & BV_MASK(w);
}

static inline uint64_t bv_set_slice_width(uint64_t v, uint32_t w, uint32_t lo,
                                          uint32_t width, uint64_t s) {
  return bv_set_slice(v, w, lo + width - 1, lo, s);
}

static inline uint64_t bv_concat(uint64_t hi, uint32_t hi_w, uint64_t lo,
                                 uint32_t lo_w) {
  return (lo | (hi << lo_w)) & BV_MASK(hi_w + lo_w);
}

static inline uint64_t bv_and(uint64_t x, uint64_t y) { return x & y; }
static inline uint64_t bv_or(uint64_t x, uint64_t y) { return x | y; }
static inline uint64_t bv_xor(uint64_t x, uint64_t y) { return x ^ y; }
static inline uint64_t bv_not(uint64_t x, uint32_t w) {
  return ~x & BV_MASK(w);
}

static inline uint64_t bv_add(uint64_t x, uint64_t y, uint32_t w) {
  return (x + y) & BV_MASK(w);
}

static inline uint64_t bv_sub(uint64_t x, uint64_t y, uint32_t w) {
  return (x - y) & BV_MASK(w);
}

static inline bool bv_eq(uint64_t x, uint64_t y) { return x == y; }

// Signed interpretation of a w-bit value.
static inline int64_t bv_to_s64(uint64_t v, uint32_t w) {
  if (w == 0)
    return 0;
  if (w >= 64)
    return (int64_t)v;
  if ((v >> (w - 1)) & 1)
    return (int64_t)(v | ~BV_MASK(w));
  return (int64_t)v;
}

// ASL standard library
static inline int64_t asl_UInt(uint64_t x) { return (int64_t)x; }
static inline int64_t asl_SInt(uint64_t x, uint32_t w) {
  return bv_to_s64(x, w);
}
static inline uint64_t asl_Zeros(uint32_t n) { (void)n; return 0; }
static inline uint64_t asl_Ones(uint32_t n) { return BV_MASK(n); }
static inline bool asl_IsZero(uint64_t x) { return x == 0; }
static inline bool asl_IsOnes(uint64_t x, uint32_t w) {
  return x == BV_MASK(w);
}

static inline uint64_t asl_ZeroExtend(uint64_t x, uint32_t new_w) {
  return x & BV_MASK(new_w);
}

static inline uint64_t asl_SignExtend(uint64_t x, uint32_t old_w,
                                      uint32_t new_w) {
  return (uint64_t)bv_to_s64(x, old_w) & BV_MASK(new_w);
}

static inline uint64_t asl_Replicate(uint64_t x, uint32_t x_w,
                                     uint32_t result_w) {
  if (x_w == 0)
    return 0;
  uint64_t r = 0;
  for (uint32_t i = 0; i < result_w; i++)
    r |= ((x >> (i % x_w)) & 1) << i;
  return r & BV_MASK(result_w);
}

static inline int64_t asl_BitCount(uint64_t x) {
  return __builtin_popcountll(x);
}

static inline int64_t asl_LowestSetBit(uint64_t x, uint32_t w) {
  if (x == 0)
    return w;
  return __builtin_ctzll(x);
}

static inline int64_t asl_HighestSetBit(uint64_t x) {
  if (x == 0)
    return -1;
  return 63 - __builtin_clzll(x);
}

static inline int64_t asl_CountLeadingZeroBits(uint64_t x, uint32_t w) {
  if (x == 0)
    return w;
  return (int64_t)w - 1 - asl_HighestSetBit(x);
}

static inline int64_t asl_CountLeadingSignBits(uint64_t x, uint32_t w) {
  uint64_t top = bv_slice(x, w - 1, 1);
  uint64_t bot = bv_slice(x, w - 2, 0);
  return asl_CountLeadingZeroBits(bv_xor(top, bot), w - 1);
}

static inline uint64_t asl_LSL(uint64_t x, uint32_t w, int64_t shift) {
  if (shift <= 0)
    return x;
  if (shift >= (int64_t)w)
    return 0;
  return (x << shift) & BV_MASK(w);
}

static inline uint64_t asl_LSR(uint64_t x, uint32_t w, int64_t shift) {
  if (shift <= 0)
    return x;
  if (shift >= (int64_t)w)
    return 0;
  return x >> shift;
}

static inline uint64_t asl_ASR(uint64_t x, uint32_t w, int64_t shift) {
  if (shift <= 0)
    return x;
  int64_t sval = bv_to_s64(x, w);
  return (uint64_t)(sval >> shift) & BV_MASK(w);
}

static inline uint64_t asl_ROR(uint64_t x, uint32_t w, int64_t shift) {
  if (w == 0)
    return x;
  uint32_t s = (uint32_t)(shift % (int64_t)w);
  if (s == 0)
    return x;
  return ((x >> s) | (x << (w - s))) & BV_MASK(w);
}

static inline int64_t asl_exp_int(int64_t base, int64_t exp) {
  int64_t result = 1;
  for (int64_t i = 0; i < exp; i++)
    result *= base;
  return result;
}

static inline void asl_assert(bool cond, const char *msg) {
  if (!cond) {
    fprintf(stderr, "ASL assertion failed: %s\n", msg);
    abort();
  }
}

static inline int64_t asl_Min_int(int64_t a, int64_t b) {
  return a < b ? a : b;
}
static inline int64_t asl_Max_int(int64_t a, int64_t b) {
  return a > b ? a : b;
}
static inline int64_t asl_Abs_int(int64_t x) { return x < 0 ? -x : x; }

static inline uint64_t asl_AlignDown(uint64_t x, int64_t y) {
  uint64_t mask = ~((UINT64_C(1) << y) - 1);
  return x & mask;
}

// CPU state
#define ASLRT_NUM_REGS 32
#define ASLRT_DEFAULT_MEM_SIZE (256 * 1024 * 1024)

typedef void (*aslrt_syscall_handler_t)(void *state, uint16_t imm);

typedef struct {
  uint64_t regs[ASLRT_NUM_REGS];
  uint64_t sp;
  uint64_t pc;
  uint8_t *mem;
  uint64_t mem_size;
  aslrt_syscall_handler_t syscall_handler;
} aslrt_state_t;

static inline void aslrt_init(aslrt_state_t *s) {
  memset(s->regs, 0, sizeof(s->regs));
  s->sp = 0;
  s->pc = 0;
  s->mem = (uint8_t *)calloc(ASLRT_DEFAULT_MEM_SIZE, 1);
  s->mem_size = ASLRT_DEFAULT_MEM_SIZE;
  s->syscall_handler = 0;
}

static inline void aslrt_free(aslrt_state_t *s) { free(s->mem); }

static inline uint64_t aslrt_X(aslrt_state_t *s, int64_t n) {
  if (n == 31)
    return 0;
  return s->regs[n];
}

static inline void aslrt_X_set(aslrt_state_t *s, int64_t n, uint64_t val) {
  if (n != 31)
    s->regs[n] = val;
}

static inline uint64_t aslrt_SP(aslrt_state_t *s) { return s->sp; }

static inline void aslrt_SP_set(aslrt_state_t *s, uint64_t val) {
  s->sp = val;
}

static inline uint64_t aslrt_Mem(aslrt_state_t *s, uint32_t size_bits,
                                 uint64_t addr) {
  uint32_t bytes = size_bits / 8;
  uint64_t val = 0;
  for (uint32_t i = 0; i < bytes && (addr + i) < s->mem_size; i++)
    val |= (uint64_t)s->mem[addr + i] << (i * 8);
  return val;
}

static inline void aslrt_Mem_set(aslrt_state_t *s, uint32_t size_bits,
                                 uint64_t addr, uint64_t val) {
  uint32_t bytes = size_bits / 8;
  for (uint32_t i = 0; i < bytes && (addr + i) < s->mem_size; i++)
    s->mem[addr + i] = (uint8_t)(val >> (i * 8));
}

static inline void aslrt_syscall(aslrt_state_t *s, uint64_t imm) {
  if (s->syscall_handler)
    s->syscall_handler(s, (uint16_t)imm);
}

#endif // ASLRT_H
