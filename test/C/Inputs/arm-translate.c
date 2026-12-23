// Compares the translation roots of a system with a page walk written from the
// rules of the Arm Architecture Reference Manual, on random registers and
// random translation tables. With EL2, a second stage translates the accesses
// of EL0 and EL1 and the walks of their first stage. With EL3, the lower levels
// have two Security states, and the registers select any size of addresses.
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
  // The Exception level that takes the exception, or zero.
  int target;
  int exception;
  int iss;
  u64 address;
  // The page of the intermediate physical address, when the fault reports it.
  int reported;
  u64 page;
};

// The registers of a stage of translation, and the access that it translates.
struct access {
  enum kind kind;
  u64 address;
  int aligned;
  int target;
  // Whether the access is that of a walk of the first stage.
  int walk;
  // Whether external aborts go to EL3.
  int routed;
};

// The bit of a physical address that is in the Secure address space.
#define SECURE (1ull << 63)

static u64 state = 88172645463325252ull, seed;
static struct fault got, want;
static u64 reads[2][32];
static int numReads[2], failingRead;
// The mask of most addresses in the descriptors.
static u64 reach;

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
  u64 d = (h & 0x0000fffffffff000ull) | (g & 0xfff00000000003fcull);
  if (bits(g, 31, 27))
    d &= reach | ~0x0000ffffffffffffull;
  d |= (u64)(bits(g, 15, 12) != 0) << 10;
  d |= (u64)(bits(g, 19, 16) != 0) << 0;
  d |= (u64)(bits(g, 22, 20) != 0) << 1;
  // The attributes of a table restrict the later levels in a few tables.
  if (bits(g, 25, 24))
    d &= ~(0x1full << 59);
  return d;
}

ISAKIT_CUT_AArch64_TakeException {
  got.target = a3 == 0 ? a0 : 0;
  got.exception = a1.exceptype;
  got.iss = a1.syndrome.iss;
  got.address = a1.vaddress;
  got.reported = a1.ipavalid;
  got.page = a1.ipavalid ? (u64)a1.ipaddress >> 12 : 0;
}

ISAKIT_CUT_Hint_Branch {}

ISAKIT_CUT_GenPARTID { return (typeof(isakit_cut_GenPARTID(s, a0, a1))){0}; }

ISAKIT_CUT_isakit_read_physical_64 {
  int n = numReads[0]++;
  if (n < 32)
    reads[0][n] = a0 | (a1 ? SECURE : 0);
  return (typeof(isakit_cut_isakit_read_physical_64(s, a0, a1))){
      .f0 = n != failingRead, .f1 = descriptorAt(a0 | (a1 ? SECURE : 0))};
}

// The description of the instruction of a second stage fault.
#define DESCRIPTION 0x5b3

#ifdef ISAKIT_CUT_LSInstructionSyndrome
ISAKIT_CUT_LSInstructionSyndrome { return DESCRIPTION; }
#endif

static int isWrite(enum kind kind) {
  return kind == STORE || kind == STORE_RELEASE || kind == ZERO ||
         kind == STORE_EXCLUSIVE;
}

// Records a fault of the first stage, or of any alignment.
static int fault(const struct access *a, int code) {
  want = (struct fault){
      .target = a->routed && (code & 0x3c) == 0x14 ? 3 : a->target,
      .exception = a->kind == FETCH ? ISAKIT_Exception_InstructionAbort
                                    : ISAKIT_Exception_DataAbort,
      .iss = code | isWrite(a->kind) << 6,
      .address = a->address};
  return 0;
}

// Reads a descriptor of the walk, or returns zero when nothing responds.
static int readDescriptor(u64 address, u64 *d) {
  int n = numReads[1]++;
  if (n < 32)
    reads[1][n] = address;
  *d = descriptorAt(address);
  return n != failingRead;
}

static int secondStage(const struct isakit_state *s, const struct access *a,
                       u64 ipa, u64 *pa);

static int isSecure(const struct isakit_state *s) {
#ifdef ISAKIT_STATE_SCR_EL3
  return s->PSTATE.EL == 3 || !bits(s->SCR_EL3, 0, 0);
#else
  return (void)s, 0;
#endif
}

// Returns whether an address exceeds the size that a register selects, which is
// at most the 48 bits of the processor.
static int exceeds(u64 address, unsigned size) {
  static const int sizes[] = {32, 36, 40, 42, 44, 48, 48, 48};
  return bits(address, 47, 0) >> sizes[size] != 0;
}

// Translates an address, or returns zero and records the fault.
static int translate(const struct isakit_state *s, enum kind kind, u64 va,
                     int privileged, int aligned, u64 *pa) {
  int el = privileged ? s->PSTATE.EL : 0;
  int host = el >= 2, secure = isSecure(s);
  u64 tcr = s->TCR_EL1, sctlr = s->SCTLR_EL1, mair = s->MAIR_EL1;
  u64 ttbr0 = s->TTBR0_EL1;
  struct access a = {kind, va, aligned, 1, 0, 0};
  int flat = !bits(sctlr, 0, 0), normal = 0;
#ifdef ISAKIT_STATE_HCR_EL2
  if (el == 2) {
    tcr = s->TCR_EL2, sctlr = s->SCTLR_EL2, mair = s->MAIR_EL2;
    ttbr0 = s->TTBR0_EL2;
    flat = !bits(sctlr, 0, 0);
  } else if (!host && !secure) {
    // TGE and DC turn the first stage off, and DC gives data the attributes of
    // Normal memory.
    int dc = bits(s->HCR_EL2, 12, 12), tge = bits(s->HCR_EL2, 27, 27);
    flat |= dc || tge;
    normal = dc;
    if (tge)
      a.target = 2;
  }
  if (host)
    a.target = el;
#endif
#ifdef ISAKIT_STATE_SCR_EL3
  if (el == 3) {
    tcr = s->TCR_EL3, sctlr = s->SCTLR_EL3, mair = s->MAIR_EL3;
    ttbr0 = s->TTBR0_EL3;
    flat = !bits(sctlr, 0, 0);
  }
  a.routed = bits(s->SCR_EL3, 3, 3);
#endif
  if (kind == FETCH && bits(va, 1, 0)) {
    want = (struct fault){.target = a.target,
                          .exception = ISAKIT_Exception_PCAlignment,
                          .address = va};
    return 0;
  }
  // An ordered access of eight bytes may not cross sixteen, unless nAA is set.
  int ordered = kind == LOAD_ACQUIRE || kind == STORE_RELEASE;
  if (!aligned && (bits(sctlr, 1, 1) || kind >= ATOMIC ||
                   (ordered && !bits(sctlr, 6, 6) && bits(va, 3, 0) > 8)))
    return fault(&a, 0x21);

  // EL2 and EL3 have one range of addresses.
  int upper = !host && bits(va, 55, 55);
  int ignore = host ? 20 : 37 + upper;
  int top = bits(tcr, ignore, ignore) ? 55 : 63;
  if (flat) {
    if (bits(va, top, 48))
      return fault(&a, 0x00);
    // The map is flat, and data is Device memory.
    if (!normal && (!aligned || kind == ZERO))
      return fault(&a, 0x21);
    return secondStage(s, &a, bits(va, 47, 0) | (secure ? SECURE : 0), pa);
  }

  int size = 64 - (upper ? bits(tcr, 21, 16) : bits(tcr, 5, 0));
  if (size > 48 || size < 25 ||
      (!host && bits(tcr, upper ? 23 : 7, upper ? 23 : 7)) ||
      bits(va, top, size) != (upper ? bits(~0ull, top, size) : 0))
    return fault(&a, 0x04);
  unsigned outputSize = host ? bits(tcr, 18, 16) : bits(tcr, 34, 32);
  int level = 4 - (size - 12 + 8) / 9;
  int high = size - 1;
  int low = 12 + 9 * (3 - level);
  u64 ttbr = upper ? s->TTBR1_EL1 : ttbr0;
  int alignment = high - low + 4;
  u64 table = bits(ttbr, 47, alignment) << alignment, d;
  int readOnly = 0, noEL0 = 0, uxn = 0, pxn = 0, secureTable = secure;
  if (exceeds(table, outputSize))
    return fault(&a, 0x00);
  for (;; ++level, high = low - 1, low -= 9) {
    u64 address = table | bits(va, high, low) << 3;
    address |= secureTable ? SECURE : 0;
    struct access walk = a;
    walk.walk = 1;
    if (!secondStage(s, &walk, address, &address))
      return 0;
    if (!readDescriptor(address, &d))
      return fault(&a, 0x14 + level);
    int page = bits(d, 1, 1);
    if (!bits(d, 0, 0) || (!page && (level == 0 || level == 3)))
      return fault(&a, 0x04 + level);
    if (!page || level == 3)
      break;
    readOnly |= bits(d, 62, 62);
    noEL0 |= bits(d, 61, 61);
    uxn |= bits(d, 60, 60);
    pxn |= bits(d, 59, 59);
    secureTable &= !bits(d, 63, 63);
    table = bits(d, 47, 12) << 12;
    if (exceeds(table, outputSize))
      return fault(&a, 0x00 + level);
  }
  u64 output = bits(d, 47, low) << low;
  if (exceeds(output, outputSize))
    return fault(&a, 0x00 + level);
  // The tables in Non-secure memory describe Non-secure memory.
  int secureOutput = secureTable && !bits(d, 5, 5);

  readOnly |= bits(d, 7, 7);
  noEL0 |= !bits(d, 6, 6);
  uxn |= bits(d, 54, 54);
  pxn |= bits(d, 53, 53);
  int canRead = el || !noEL0;
  int canWrite = canRead && !readOnly;
  // EL2 and EL3 have one bit that forbids execution.
  int canExecute = host ? !uxn : el ? !pxn && (noEL0 || readOnly) : !uxn;
  if (bits(sctlr, 19, 19) && canWrite)
    canExecute = 0;
#ifdef ISAKIT_STATE_SCR_EL3
  if (secure && !secureOutput && bits(s->SCR_EL3, 9, 9))
    canExecute = 0;
#endif
  int device = !bits(mair, 8 * bits(d, 4, 2) + 7, 8 * bits(d, 4, 2) + 4);
  if (!bits(d, 10, 10))
    return fault(&a, 0x08 + level);
  // Zeroing a block of Device memory is an alignment fault too.
  if (device && (!aligned || kind == ZERO))
    return fault(&a, 0x21);
  if (!(kind == FETCH    ? canExecute
        : isWrite(kind)  ? canWrite
        : kind == ATOMIC ? canRead && canWrite
                         : canRead)) {
    fault(&a, 0x0c + level);
    // An atomic access that may not read reports a read.
    if (kind == ATOMIC && canRead)
      want.iss |= 1 << 6;
    return 0;
  }
  output |= bits(va, low - 1, 0) | (secureOutput ? SECURE : 0);
  return secondStage(s, &a, output, pa);
}

#ifdef ISAKIT_STATE_HCR_EL2
// Records a fault of the second stage. The syndrome of a data access has the
// description of the instruction, except for an access of a walk.
static int secondFault(const struct access *a, int code, u64 ipa) {
  struct access access = *a;
  access.target = 2;
  fault(&access, code | a->walk << 7);
  int external = (code & 0x3c) == 0x14;
  int permission = (code & 0x3c) == 0x0c, alignment = code == 0x21;
  if (!a->walk && a->kind != FETCH && !external)
    want.iss |= DESCRIPTION << 14;
  want.reported = !external && !alignment && (!permission || a->walk);
  want.page = want.reported ? ipa >> 12 : 0;
  return 0;
}
#endif

// Translates an intermediate physical address, or returns zero and records the
// fault.
static int secondStage(const struct isakit_state *s, const struct access *a,
                       u64 ipa, u64 *pa) {
  *pa = ipa;
#ifdef ISAKIT_STATE_HCR_EL2
  u64 hcr = s->HCR_EL2, vtcr = s->VTCR_EL2, vttbr = s->VTTBR_EL2, d;
  if (s->PSTATE.EL >= 2 || isSecure(s) ||
      !(bits(hcr, 0, 0) || bits(hcr, 12, 12)))
    return 1;
  // The first level resolves up to four bits more than the others do, which
  // select one of up to sixteen tables that are next to each other.
  int size = 64 - bits(vtcr, 5, 0), start = bits(vtcr, 7, 6);
  int level = 2 - start, low = 12 + 9 * (3 - level);
  if (start == 3 || size > 48 || size < 25 || size <= low ||
      size > low + 9 + 4 || bits(ipa, 47, size))
    return secondFault(a, 0x04, ipa);
  int high = size - 1, alignment = high - low + 4;
  u64 table = bits(vttbr, 47, alignment) << alignment;
  unsigned outputSize = bits(vtcr, 18, 16);
  if (exceeds(table, outputSize))
    return secondFault(a, 0x00, ipa);
  for (;; ++level, high = low - 1, low -= 9) {
    if (!readDescriptor(table | bits(ipa, high, low) << 3, &d))
      return secondFault(a, 0x14 + level, ipa);
    int page = bits(d, 1, 1);
    if (!bits(d, 0, 0) || (!page && (level == 0 || level == 3)))
      return secondFault(a, 0x04 + level, ipa);
    if (!page || level == 3)
      break;
    table = bits(d, 47, 12) << 12;
    if (exceeds(table, outputSize))
      return secondFault(a, 0x00 + level, ipa);
  }
  u64 output = bits(d, 47, low) << low;
  if (exceeds(output, outputSize))
    return secondFault(a, 0x00 + level, ipa);
  int canRead = bits(d, 6, 6), canWrite = bits(d, 7, 7);
  int canExecute = !bits(d, 54, 54), device = !bits(d, 5, 4);
  if (!bits(d, 10, 10))
    return secondFault(a, 0x08 + level, ipa);
  if (!a->walk && device && (!a->aligned || a->kind == ZERO))
    return secondFault(a, 0x21, ipa);
  int allowed = a->walk             ? canRead && !(bits(hcr, 2, 2) && device)
                : a->kind == FETCH  ? canExecute
                : isWrite(a->kind)  ? canWrite
                : a->kind == ATOMIC ? canRead && canWrite
                                    : canRead;
  if (!allowed) {
    secondFault(a, 0x0c + level, ipa);
    if (!a->walk && a->kind == ATOMIC && canRead)
      want.iss |= 1 << 6;
    return 0;
  }
  *pa = output | bits(ipa, low - 1, 0);
#endif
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
#ifdef ISAKIT_STATE_HCR_EL2
  static const int starts[] = {2, 2, 1, 1};
  int second = random64() % 4;
  s.PSTATE.EL = random64() % 3;
  s.TCR_EL2 = 0x80853500 | sizes[random64() % 4] | (random64() & 1) << 20;
  s.VTCR_EL2 = 0x80053500 | sizes[second] | starts[second] << 6;
  if (percent(10))
    s.VTCR_EL2 ^= (random64() & 3) << 6;
  s.SCTLR_EL2 = s.SCTLR_EL1;
  s.MAIR_EL2 = s.MAIR_EL1;
  s.TTBR0_EL2 = random64();
  s.VTTBR_EL2 = random64();
  s.HCR_EL2 = 1ull << 31 | percent(70) | percent(15) << 2 | percent(5) << 12;
  if (!s.PSTATE.EL)
    s.HCR_EL2 |= percent(10) << 27;
  // The other controls of a half without walks have no effect.
  if (bits(s.TCR_EL1, 7, 7) && percent(50))
    s.TCR_EL1 ^= random64() & 0xff3f;
  if (bits(s.TCR_EL1, 23, 23) && percent(50))
    s.TCR_EL1 ^= (random64() & 0xff3f) << 16;
#endif
  reach = 0x0000ffffffffffffull;
#ifdef ISAKIT_STATE_SCR_EL3
  static const int reaches[] = {32, 36, 40, 42, 44, 48};
  s.PSTATE.EL = random64() % 4;
  s.SCR_EL3 = 0x430 | (random64() & 1) | percent(20) << 3 | percent(20) << 9;
  if (s.PSTATE.EL == 2)
    s.SCR_EL3 |= 1;
  s.TCR_EL3 = 0x80853500 | sizes[random64() % 4] | (random64() & 1) << 20;
  s.SCTLR_EL3 = bits(s.SCTLR_EL1, 31, 0);
  s.MAIR_EL3 = s.MAIR_EL1;
  s.TTBR0_EL3 = random64();
  // Any size of the addresses, and any attributes of the walks.
  if (percent(70)) {
    u64 low = 14 + random64() % 28, high = 14 + random64() % 28;
    u64 output = random64() % 8, attributes = random64() & 0x3f00;
    s.TCR_EL1 = (s.TCR_EL1 & ~0x73f3f3f3full) | output << 32 | high << 16 |
                (random64() & 0x3f000000) | attributes | low;
    s.TCR_EL2 = (s.TCR_EL2 & ~0x73f3full) | output << 16 | attributes | low;
    s.TCR_EL3 = (s.TCR_EL3 & ~0x73f3full) | output << 16 | attributes | low;
    int size = 14 + random64() % 28, level = 4 - (64 - size - 4) / 9;
    // The tables of the next level are next to each other.
    if (level < 2 && 64 - size <= 12 + 9 * (3 - level) + 4 && percent(50))
      ++level;
    s.VTCR_EL2 = 0x80000000 | (random64() % 8) << 16 | attributes |
                 (2 - level) << 6 | size;
    reach >>= 48 - reaches[random64() % 6];
  }
  u64 mask = reach | ~0x0000ffffffffffffull;
  if (percent(90))
    s.TTBR0_EL1 &= mask, s.TTBR1_EL1 &= mask, s.TTBR0_EL2 &= mask,
        s.TTBR0_EL3 &= mask, s.VTTBR_EL2 &= mask;
#endif
  return s;
}

static u64 randomAddress(const struct isakit_state *s) {
  int upper = s->PSTATE.EL < 2 && random64() & 1;
  u64 tcr = s->TCR_EL1;
#ifdef ISAKIT_STATE_HCR_EL2
  if (s->PSTATE.EL == 2)
    tcr = s->TCR_EL2;
#endif
#ifdef ISAKIT_STATE_SCR_EL3
  if (s->PSTATE.EL == 3)
    tcr = s->TCR_EL3;
#endif
  int size = 64 - (upper ? bits(tcr, 21, 16) : bits(tcr, 5, 0));
  if (size < 1 || size > 48)
    size = 48;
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
    int privileged = kind > STORE || s.PSTATE.EL >= 2 || random64() & 1;
    int aligned = kind == FETCH || kind == ZERO || percent(75);
    if (kind == FETCH && percent(97))
      va &= ~3ull;
    s.PC = va;
    u64 operand = kind == ZERO ? random64() : va;
    failingRead = percent(10) ? random64() % 8 : -1;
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
        (ok && pa[0] != pa[1]) || got.target != want.target ||
        got.exception != want.exception || got.iss != want.iss ||
        got.address != want.address || got.reported != want.reported ||
        got.page != want.page || numReads[0] != numReads[1] ||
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
