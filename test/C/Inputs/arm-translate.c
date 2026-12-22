// Compares the translation roots of a system with a page walk written from the
// rules of the Arm Architecture Reference Manual, on random registers and
// random translation tables.
#include "model.h"
#include <stdio.h>
#include <string.h>

typedef unsigned long long u64;

enum kind {
  LOAD,
  STORE,
  FETCH,
  LOAD_ACQUIRE,
  STORE_RELEASE,
  ZERO,
  ATOMIC,
  LOAD_EXCLUSIVE,
  STORE_EXCLUSIVE
};

struct fault {
  int taken;
  int exception;
  int iss;
  u64 address;
};

static u64 state = 88172645463325252ull, seed;
static struct fault got, want;
static u64 reads[2][8];
static int numReads[2], failingRead;

static u64 random64(void) {
  state ^= state << 13;
  state ^= state >> 7;
  state ^= state << 17;
  return state * 0x2545f4914f6cdd1dull;
}

static int percent(unsigned p) { return random64() % 100 < p; }

static u64 bits(u64 x, int high, int low) {
  return x >> low & (~0ull >> (63 - (high - low)));
}

static u64 hash(u64 x) {
  x ^= seed;
  x = (x ^ x >> 33) * 0xff51afd7ed558ccdull;
  x = (x ^ x >> 33) * 0xc4ceb9fe1a85ec53ull;
  return x ^ x >> 33;
}

// Returns the descriptor in memory at an address, which is mostly valid.
static u64 descriptorAt(u64 address) {
  u64 h = hash(address), g = hash(~address);
  u64 d = (h & 0x0000fffffffff000ull) | (g & 0xfff00000000003dcull);
  d |= (u64)(bits(g, 15, 12) != 0) << 10;
  d |= (u64)(bits(g, 19, 16) != 0) << 0;
  d |= (u64)(bits(g, 22, 20) != 0) << 1;
  // The attributes of a table restrict the later levels in a few tables.
  if (bits(g, 25, 24))
    d &= ~(0x1full << 59);
  return d;
}

ISAKIT_CUT_AArch64_TakeException {
  got.taken = a0 == 1 && a3 == 0;
  got.exception = a1.exceptype;
  got.iss = a1.syndrome.iss;
  got.address = a1.vaddress;
}

ISAKIT_CUT_Hint_Branch {}

ISAKIT_CUT_GenPARTID { return (typeof(isakit_cut_GenPARTID(s, a0, a1))){0}; }

ISAKIT_CUT_isakit_read_physical_64 {
  int n = numReads[0]++;
  if (n < 8)
    reads[0][n] = a0;
  return (typeof(isakit_cut_isakit_read_physical_64(s, a0))){
      .f0 = n != failingRead, .f1 = descriptorAt(a0)};
}

static int fault(int exception, int iss, u64 address) {
  want = (struct fault){1, exception, iss, address};
  return 0;
}

// Translates an address, or returns zero and records the fault.
static int translate(const struct isakit_state *s, enum kind kind, u64 va,
                     int privileged, int aligned, u64 *pa) {
  u64 tcr = s->TCR_EL1, sctlr = s->SCTLR_EL1;
  int el = privileged ? s->PSTATE.EL : 0;
  int exception = kind == FETCH ? ISAKIT_Exception_InstructionAbort
                                : ISAKIT_Exception_DataAbort;
  int write = kind == STORE || kind == STORE_RELEASE || kind == ZERO ||
              kind == STORE_EXCLUSIVE;
  int wnr = write << 6;
  if (kind == FETCH && bits(va, 1, 0))
    return fault(ISAKIT_Exception_PCAlignment, 0, va);
  // An ordered access of eight bytes may not cross sixteen, unless nAA is set.
  int ordered = kind == LOAD_ACQUIRE || kind == STORE_RELEASE;
  if (!aligned && (bits(sctlr, 1, 1) || kind >= ATOMIC ||
                   (ordered && !bits(sctlr, 6, 6) && bits(va, 3, 0) > 8)))
    return fault(exception, 0x21 | wnr, va);

  int upper = bits(va, 55, 55);
  int top = bits(tcr, 37 + upper, 37 + upper) ? 55 : 63;
  if (!bits(sctlr, 0, 0)) {
    // The map is flat, and data is Device memory.
    if (bits(va, top, 48))
      return fault(exception, wnr, va);
    if (!aligned || kind == ZERO)
      return fault(exception, 0x21 | wnr, va);
    *pa = bits(va, 47, 0);
    return 1;
  }

  int size = 64 - (upper ? bits(tcr, 21, 16) : bits(tcr, 5, 0));
  if (bits(tcr, upper ? 23 : 7, upper ? 23 : 7) ||
      bits(va, top, size) != (upper ? bits(~0ull, top, size) : 0))
    return fault(exception, 0x04 | wnr, va);
  int level = 4 - (size - 12 + 8) / 9;
  int high = size - 1;
  int low = 12 + 9 * (3 - level);
  u64 ttbr = upper ? s->TTBR1_EL1 : s->TTBR0_EL1;
  int alignment = high - low + 4;
  u64 table = bits(ttbr, 47, alignment) << alignment, d;
  int readOnly = 0, noEL0 = 0, uxn = 0, pxn = 0;
  for (;; ++level, high = low - 1, low -= 9) {
    u64 address = table | bits(va, high, low) << 3;
    int n = numReads[1]++;
    reads[1][n] = address;
    if (n == failingRead)
      return fault(exception, 0x14 + level | wnr, va);
    d = descriptorAt(address);
    int page = bits(d, 1, 1);
    if (!bits(d, 0, 0) || (!page && (level == 0 || level == 3)))
      return fault(exception, 0x04 + level | wnr, va);
    if (!page || level == 3)
      break;
    readOnly |= bits(d, 62, 62);
    noEL0 |= bits(d, 61, 61);
    uxn |= bits(d, 60, 60);
    pxn |= bits(d, 59, 59);
    table = bits(d, 47, 12) << 12;
  }

  readOnly |= bits(d, 7, 7);
  noEL0 |= !bits(d, 6, 6);
  uxn |= bits(d, 54, 54);
  pxn |= bits(d, 53, 53);
  int canRead = el || !noEL0;
  int canWrite = canRead && !readOnly;
  int canExecute = el ? !pxn && (noEL0 || readOnly) : !uxn;
  if (bits(sctlr, 19, 19) && canWrite)
    canExecute = 0;
  int device = !bits(s->MAIR_EL1, 8 * bits(d, 4, 2) + 7, 8 * bits(d, 4, 2) + 4);
  if (!bits(d, 10, 10))
    return fault(exception, 0x08 + level | wnr, va);
  // Zeroing a block of Device memory is an alignment fault too.
  if (device && (!aligned || kind == ZERO))
    return fault(exception, 0x21 | wnr, va);
  // An atomic access that may not read reports a read.
  if (kind == ATOMIC && canRead)
    wnr = 1 << 6;
  if (!(kind == FETCH    ? canExecute
        : write          ? canWrite
        : kind == ATOMIC ? canRead && canWrite
                         : canRead))
    return fault(exception, 0x0c + level | wnr, va);
  *pa = bits(d, 47, low) << low | bits(va, low - 1, 0);
  return 1;
}

static struct isakit_state randomState(void) {
  static const int sizes[] = {16, 17, 24, 25};
  static const u64 attributes[] = {0x00, 0x04, 0x0c, 0x44, 0xbb, 0xff};
  struct isakit_state s = {0};
  // The pinned bits of TCR_EL1, with random values of the bits of features that
  // the processor does not implement.
  u64 tcr = 0x5b5003500ull | random64() << 35;
  tcr |= (u64)sizes[random64() % 4] << 16 | sizes[random64() % 4];
  tcr |= (random64() & 1) << 22;
  tcr |= (u64)percent(4) << 23 | percent(4) << 7;
  s.TCR_EL1 = tcr;
  s.SCTLR_EL1 = percent(92) | percent(15) << 1 | percent(15) << 6 |
                percent(15) << 19 | random64() << 32;
  s.PSTATE.EL = random64() & 1;
  s.TTBR0_EL1 = random64();
  s.TTBR1_EL1 = random64();
  for (int i = 0; i < 8; ++i)
    s.MAIR_EL1 |= (isakit_b64)attributes[random64() % 6] << 8 * i;
  return s;
}

static u64 randomAddress(const struct isakit_state *s) {
  int upper = random64() & 1;
  u64 tcr = s->TCR_EL1;
  int size = 64 - (upper ? bits(tcr, 21, 16) : bits(tcr, 5, 0));
  u64 va = bits(random64(), size - 1, 0) | (upper ? ~0ull << size : 0);
  if (percent(10))
    va ^= 1ull << random64() % 64;
  if (percent(20))
    va = bits(va, 55, 0) | random64() << 56;
  if (!bits(s->SCTLR_EL1, 0, 0) && percent(70))
    va = bits(va, 47, 0);
  return va;
}

#define TRANSLATE(name, ...)                                                   \
  do {                                                                         \
    struct isakit_root_translate_##name##_args args = {.address = va,          \
                                                       __VA_ARGS__};           \
    struct isakit_root_translate_##name##_result result = {0};                 \
    outcome = isakit_root_translate_##name(&s, &args, &result);                \
    pa[0] = result.value;                                                      \
  } while (0)

int main(void) {
  int cases = 2000000, translated = 0, wrong = 0;
  int codes[64] = {0}, distinct = 0;
  for (int i = 0; i < cases; ++i) {
    seed = random64();
    struct isakit_state s = randomState();
    u64 va = randomAddress(&s), pa[2] = {0};
    enum kind kind = random64() % 9;
    int privileged = kind > STORE || random64() & 1;
    int aligned = kind == FETCH || kind == ZERO || percent(75);
    if (kind == FETCH && percent(97))
      va &= ~3ull;
    s.PC = va;
    u64 operand = kind == ZERO ? random64() : va;
    failingRead = percent(5) ? random64() % 4 : -1;
    numReads[0] = numReads[1] = 0;
    got = want = (struct fault){0};
    isakit_outcome outcome = ISAKIT_OUTCOME_Undecoded;
    switch (kind) {
    case LOAD:
      TRANSLATE(load, .aligned = aligned, .privileged = privileged);
      break;
    case STORE:
      TRANSLATE(store, .aligned = aligned, .privileged = privileged);
      break;
    case FETCH:
      TRANSLATE(fetch);
      break;
    case LOAD_ACQUIRE:
      TRANSLATE(load_acquire, .aligned = aligned, .size = 8);
      break;
    case STORE_RELEASE:
      TRANSLATE(store_release, .aligned = aligned, .size = 8);
      break;
    case ZERO:
      // The fault address register holds the operand.
      TRANSLATE(zero, .register_ = operand);
      break;
    case ATOMIC:
      TRANSLATE(atomic, .aligned = aligned);
      break;
    case LOAD_EXCLUSIVE:
      TRANSLATE(load_exclusive, .aligned = aligned);
      break;
    case STORE_EXCLUSIVE:
      TRANSLATE(store_exclusive, .aligned = aligned);
      break;
    }
    int ok = translate(&s, kind, va, privileged, aligned, &pa[1]);
    translated += ok;
    if (!ok)
      want.address = operand;
    if (!ok && want.exception != ISAKIT_Exception_PCAlignment)
      distinct += !codes[want.iss & 63]++;
    if (outcome != (ok ? ISAKIT_OUTCOME_Retired
                       : ISAKIT_OUTCOME_Cut_AArch64_TakeException) ||
        (ok && pa[0] != pa[1]) || got.taken != want.taken ||
        got.exception != want.exception || got.iss != want.iss ||
        got.address != want.address || numReads[0] != numReads[1] ||
        memcmp(reads[0], reads[1], numReads[1] * sizeof(u64))) {
      if (!wrong++)
        printf("kind %d va %llx outcome %d pa %llx iss %x, expected %llx iss "
               "%x\n",
               kind, va, (int)outcome, pa[0], got.iss, pa[1], want.iss);
    }
  }
  printf("%d wrong, %d fault codes, %s\n", wrong, distinct,
         translated > cases / 10 ? "enough translated" : "too few translated");
  return wrong != 0;
}
