#ifndef ASLRT_H
#define ASLRT_H

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
  uint64_t val;
  uint32_t len;
} bv_t;

#define BV_MASK(n) ((n) >= 64 ? ~0ULL : (1ULL << (n)) - 1)

static inline bv_t bv(uint32_t len, uint64_t val) {
  return (bv_t){val & BV_MASK(len), len};
}

static inline bv_t bv_zeros(uint32_t len) { return bv(len, 0); }

static inline bv_t bv_ones(uint32_t len) { return bv(len, BV_MASK(len)); }

static inline uint64_t bv_to_u64(bv_t v) { return v.val; }

static inline int64_t bv_to_s64(bv_t v) {
  if (v.len == 0)
    return 0;
  if (v.len >= 64)
    return (int64_t)v.val;
  if ((v.val >> (v.len - 1)) & 1)
    return (int64_t)(v.val | ~BV_MASK(v.len));
  return (int64_t)v.val;
}

static inline uint8_t bv_get(bv_t v, uint32_t i) {
  return (v.val >> i) & 1;
}

static inline bv_t bv_set(bv_t v, uint32_t i, uint8_t b) {
  if (b)
    v.val |= 1ULL << i;
  else
    v.val &= ~(1ULL << i);
  return v;
}

static inline bv_t bv_slice(bv_t v, uint32_t hi, uint32_t lo) {
  uint32_t new_len = hi - lo + 1;
  return bv(new_len, v.val >> lo);
}

static inline bv_t bv_slice_width(bv_t v, uint32_t lo, uint32_t width) {
  return bv(width, v.val >> lo);
}

static inline bv_t bv_set_slice(bv_t v, uint32_t hi, uint32_t lo, bv_t s) {
  uint32_t width = hi - lo + 1;
  uint64_t mask = BV_MASK(width) << lo;
  v.val = (v.val & ~mask) | ((s.val << lo) & mask);
  return v;
}

static inline bv_t bv_set_slice_width(bv_t v, uint32_t lo, uint32_t width,
                                      bv_t s) {
  return bv_set_slice(v, lo + width - 1, lo, s);
}

static inline bv_t bv_concat(bv_t hi, bv_t lo) {
  return bv(hi.len + lo.len, lo.val | (hi.val << lo.len));
}

static inline bv_t bv_and(bv_t x, bv_t y) { return bv(x.len, x.val & y.val); }
static inline bv_t bv_or(bv_t x, bv_t y) { return bv(x.len, x.val | y.val); }
static inline bv_t bv_xor(bv_t x, bv_t y) { return bv(x.len, x.val ^ y.val); }
static inline bv_t bv_not(bv_t x) { return bv(x.len, ~x.val); }

static inline bv_t bv_add(bv_t x, bv_t y) {
  return bv(x.len, x.val + y.val);
}

static inline bv_t bv_sub(bv_t x, bv_t y) {
  return bv(x.len, x.val - y.val);
}

static inline bool bv_eq(bv_t x, bv_t y) { return x.val == y.val; }

// ASL standard library
static inline int64_t asl_UInt(bv_t x) { return (int64_t)x.val; }
static inline int64_t asl_SInt(bv_t x) { return bv_to_s64(x); }
static inline bv_t asl_Zeros(uint32_t n) { return bv_zeros(n); }
static inline bv_t asl_Ones(uint32_t n) { return bv_ones(n); }
static inline bool asl_IsZero(bv_t x) { return x.val == 0; }
static inline bool asl_IsOnes(bv_t x) { return x.val == BV_MASK(x.len); }
static inline uint32_t asl_Len(bv_t x) { return x.len; }

static inline bv_t asl_ZeroExtend(uint32_t n, bv_t x) {
  return bv(n, x.val);
}

static inline bv_t asl_SignExtend(uint32_t n, bv_t x) {
  return bv(n, (uint64_t)bv_to_s64(x));
}

static inline bv_t asl_Extend(uint32_t n, bv_t x, bool is_unsigned) {
  return is_unsigned ? asl_ZeroExtend(n, x) : asl_SignExtend(n, x);
}

static inline bv_t asl_Replicate(uint32_t n, bv_t x) {
  if (x.len == 0)
    return bv_zeros(n);
  uint64_t r = 0;
  for (uint32_t i = 0; i < n; i++)
    r |= ((x.val >> (i % x.len)) & 1) << i;
  return bv(n, r);
}

static inline bv_t asl_ReplicateBit(uint32_t n, bool isZero) {
  return isZero ? bv_zeros(n) : bv_ones(n);
}

static inline int64_t asl_BitCount(bv_t x) {
  return __builtin_popcountll(x.val);
}

static inline int64_t asl_LowestSetBit(bv_t x) {
  if (x.val == 0)
    return x.len;
  return __builtin_ctzll(x.val);
}

static inline int64_t asl_HighestSetBit(bv_t x) {
  if (x.val == 0)
    return -1;
  return 63 - __builtin_clzll(x.val);
}

static inline int64_t asl_CountLeadingZeroBits(bv_t x) {
  if (x.val == 0)
    return x.len;
  return (int64_t)x.len - 1 - asl_HighestSetBit(x);
}

static inline int64_t asl_CountLeadingSignBits(bv_t x) {
  bv_t top = bv_slice(x, x.len - 1, 1);
  bv_t bot = bv_slice(x, x.len - 2, 0);
  return asl_CountLeadingZeroBits(bv_xor(top, bot));
}

static inline bv_t asl_LSL(bv_t x, int64_t shift) {
  if (shift <= 0)
    return x;
  if (shift >= (int64_t)x.len)
    return bv_zeros(x.len);
  return bv(x.len, x.val << shift);
}

static inline bv_t asl_LSR(bv_t x, int64_t shift) {
  if (shift <= 0)
    return x;
  if (shift >= (int64_t)x.len)
    return bv_zeros(x.len);
  return bv(x.len, x.val >> shift);
}

static inline bv_t asl_ASR(bv_t x, int64_t shift) {
  if (shift <= 0)
    return x;
  int64_t sval = bv_to_s64(x);
  return bv(x.len, (uint64_t)(sval >> shift));
}

static inline bv_t asl_ROR(bv_t x, int64_t shift) {
  if (x.len == 0)
    return x;
  uint32_t s = (uint32_t)(shift % (int64_t)x.len);
  if (s == 0)
    return x;
  return bv(x.len, (x.val >> s) | (x.val << (x.len - s)));
}

static inline int64_t asl_Min_int(int64_t a, int64_t b) { return a < b ? a : b; }
static inline int64_t asl_Max_int(int64_t a, int64_t b) { return a > b ? a : b; }
static inline int64_t asl_Abs_int(int64_t x) { return x < 0 ? -x : x; }

static inline bv_t asl_AlignDown(uint32_t n, bv_t x, int64_t y) {
  uint64_t mask = ~((1ULL << y) - 1);
  return bv(n, x.val & mask);
}

// AddWithCarry: (result, NZCV)
typedef struct {
  bv_t result;
  bv_t nzcv;
} asl_add_with_carry_t;

static inline asl_add_with_carry_t asl_AddWithCarry(uint32_t n, bv_t x, bv_t y,
                                                     bv_t carry_in) {
  uint64_t ci = carry_in.val & 1;
  __uint128_t usum = (__uint128_t)x.val + y.val + ci;
  uint64_t result_val = (uint64_t)usum & BV_MASK(n);

  uint8_t N_flag = (result_val >> (n - 1)) & 1;
  uint8_t Z_flag = (result_val == 0) ? 1 : 0;
  uint8_t C_flag = ((uint64_t)(usum >> n) != 0) ? 1 : 0;

  int64_t sx = bv_to_s64(bv(n, x.val));
  int64_t sy = bv_to_s64(bv(n, y.val));
  int64_t ssum = sx + sy + (int64_t)ci;
  int64_t sresult = bv_to_s64(bv(n, result_val));
  uint8_t V_flag = (sresult != ssum) ? 1 : 0;

  bv_t nzcv = bv(4, ((uint64_t)N_flag << 3) | ((uint64_t)Z_flag << 2) |
                         ((uint64_t)C_flag << 1) | V_flag);

  asl_add_with_carry_t r = {bv(n, result_val), nzcv};
  return r;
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

static inline bv_t aslrt_X(aslrt_state_t *s, uint32_t width, int64_t n) {
  if (n == 31)
    return bv_zeros(width);
  return bv(width, s->regs[n]);
}

static inline void aslrt_X_set(aslrt_state_t *s, int64_t n, bv_t val) {
  if (n != 31)
    s->regs[n] = asl_ZeroExtend(64, val).val;
}

static inline bv_t aslrt_SP(aslrt_state_t *s, uint32_t width) {
  return bv(width, s->sp);
}

static inline void aslrt_SP_set(aslrt_state_t *s, bv_t val) {
  s->sp = asl_ZeroExtend(64, val).val;
}

static inline bv_t aslrt_Mem(aslrt_state_t *s, uint32_t size_bits,
                              uint64_t addr) {
  uint32_t bytes = size_bits / 8;
  uint64_t val = 0;
  for (uint32_t i = 0; i < bytes && (addr + i) < s->mem_size; i++)
    val |= (uint64_t)s->mem[addr + i] << (i * 8);
  return bv(size_bits, val);
}

static inline void aslrt_Mem_set(aslrt_state_t *s, uint32_t size_bits,
                                  uint64_t addr, bv_t val) {
  uint32_t bytes = size_bits / 8;
  for (uint32_t i = 0; i < bytes && (addr + i) < s->mem_size; i++)
    s->mem[addr + i] = (uint8_t)(val.val >> (i * 8));
}

static inline void aslrt_syscall(aslrt_state_t *s, bv_t imm) {
  if (s->syscall_handler)
    s->syscall_handler(s, (uint16_t)imm.val);
}

#endif // ASLRT_H
