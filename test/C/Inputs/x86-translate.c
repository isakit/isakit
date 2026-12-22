// Compares the translation roots of an x86-64 system with a page walk written
// from the rules of the SDM (Vol. 3A, Paging), on random registers and random
// paging structures.
#include "model.h"
#include <stdio.h>

typedef unsigned long long u64;

enum kind { LOAD, STORE, FETCH };

enum {
  P = 1 << 0,
  RW = 1 << 1,
  US = 1 << 2,
  A = 1 << 5,
  D = 1 << 6,
  PS = 1 << 7,
  // The bits of the error code.
  ERROR_P = 1 << 0,
  ERROR_W = 1 << 1,
  ERROR_U = 1 << 2,
  ERROR_RSVD = 1 << 3,
  ERROR_I = 1 << 4
};
#define XD (1ull << 63)
#define ADDRESS_BITS 0xfffffffff000ull

static u64 random_state = 88172645463325252ull, seed;

static u64 next_random(void) {
  random_state ^= random_state << 13;
  random_state ^= random_state >> 7;
  random_state ^= random_state << 17;
  return random_state * 0x2545f4914f6cdd1dull;
}

static int percent(unsigned p) { return next_random() % 100 < p; }

static u64 hash(u64 x) {
  x ^= seed;
  x = (x ^ x >> 33) * 0xff51afd7ed558ccdull;
  x = (x ^ x >> 33) * 0xc4ceb9fe1a85ec53ull;
  return x ^ x >> 33;
}

static u64 bits(u64 x, int high, int low) {
  return x >> low & (~0ull >> (63 - (high - low)));
}

// The entry at a physical address, which is mostly present, writable, and
// accessible to the user, and sometimes maps a large page or has reserved bits.
static u64 entry(u64 address) {
  u64 choice = hash(~address), value = hash(address) & ADDRESS_BITS;
  if (bits(choice, 3, 0))
    value |= P;
  if (bits(choice, 6, 4))
    value |= RW;
  if (bits(choice, 9, 7))
    value |= US;
  value |= bits(choice, 11, 10) * A;
  if (!bits(choice, 14, 13))
    value |= PS;
  value |= bits(choice, 16, 16) << 8;
  if (!bits(choice, 20, 17))
    value |= XD;
  if (!bits(choice, 26, 21))
    value |= 1ull << (48 + bits(choice, 28, 27));
  if ((value & PS) && bits(choice, 32, 30))
    value &= ~0x3fffe000ull;
  return value;
}

static struct {
  u64 address, value;
} writes[8];
static int num_writes, num_reads;

ISAKIT_CUT_X86__Read_Physical_64 {
  ++num_reads;
  return entry(a0);
}

ISAKIT_CUT_X86__Write_Physical_8 {
  if (num_writes < 8) {
    writes[num_writes].address = a0;
    writes[num_writes].value = a2;
  }
  ++num_writes;
}

// The cuts of the delivery of events, which the translation does not call.
ISAKIT_CUT_Triple_Fault_Shutdown {}
ISAKIT_CUT_X86__Read_Linear_64 { return 0; }
ISAKIT_CUT_X86__Write_Linear_16 {}
ISAKIT_CUT_X86__Write_Linear_32 {}
ISAKIT_CUT_X86__Write_Linear_64 {}

struct access {
  enum kind kind;
  int is_user, is_implicit;
  u64 address;
};

struct walk {
  // The vector and the error code of the exception, or a negative code.
  int vector, error;
  u64 physical;
  // The addresses of the entries that the walk reads.
  u64 entries[4];
  int num_entries;
};

static int is_canonical(u64 address) {
  return (u64)((long long)(address << 16) >> 16) == address;
}

static struct walk walk(const struct isakit_state *s, struct access access) {
  int wp = bits(s->CR0, 16, 16), smep = bits(s->CR4, 20, 20),
      smap = bits(s->CR4, 21, 21), nxe = bits(s->IA32_EFER, 11, 11),
      ac = bits(s->RFLAGS, 18, 18);
  struct walk result = {.vector = 14, .error = -1};
  if (access.kind == FETCH && !is_canonical(access.address)) {
    result.vector = 13;
    result.error = 0;
    return result;
  }
  int error = (access.kind == STORE ? ERROR_W : 0) |
              (access.is_user ? ERROR_U : 0) |
              (access.kind == FETCH && (nxe || smep) ? ERROR_I : 0);
  u64 table = s->CR3 & ADDRESS_BITS, all = RW | US, any = 0;
  for (int level = 3;; --level) {
    int shift = 12 + 9 * level;
    u64 address = table + bits(access.address, shift + 8, shift) * 8;
    u64 e = entry(address);
    result.entries[result.num_entries++] = address;
    if (!(e & P)) {
      result.error = error;
      return result;
    }
    int is_large = (level == 1 || level == 2) && (e & PS);
    u64 reserved = bits(e, 51, 48);
    if (!nxe)
      reserved |= e & XD;
    if (level == 3)
      reserved |= e & PS;
    if (is_large)
      reserved |= bits(e, shift - 1, 13);
    if (reserved) {
      result.error = error | ERROR_P | ERROR_RSVD;
      return result;
    }
    all &= e;
    any |= e;
    table = e & ADDRESS_BITS;
    if (level == 0 || is_large) {
      u64 offset = (1ull << shift) - 1;
      result.physical = (table & ~offset) | (access.address & offset);
      break;
    }
  }

  int is_denied;
  if (access.kind == FETCH)
    is_denied =
        (any & XD) || (access.is_user ? !(all & US) : smep && (all & US));
  else if (access.is_user)
    is_denied = !(all & US) || (access.kind == STORE && !(all & RW));
  else
    is_denied = (smap && (all & US) && (!ac || access.is_implicit)) ||
                (access.kind == STORE && wp && !(all & RW));
  if (is_denied)
    result.error = error | ERROR_P;
  return result;
}

// Returns whether the root set the accessed flag of every entry, and the dirty
// flag of the last one for a store.
static int updates_flags(const struct walk *walk, enum kind kind) {
  int needed = 0;
  for (int i = 0; i < walk->num_entries; ++i) {
    u64 old = entry(walk->entries[i]) & 0xff, value = old | A;
    if (kind == STORE && i == walk->num_entries - 1)
      value |= D;
    if (value == old)
      continue;
    ++needed;
    int found = 0;
    for (int k = 0; k < num_writes; ++k)
      found |=
          writes[k].address == walk->entries[i] && writes[k].value == value;
    if (!found)
      return 0;
  }
  return num_writes == needed;
}

// Returns whether the root set the dirty flag of an entry.
static int sets_dirty(void) {
  for (int k = 0; k < num_writes; ++k)
    if ((writes[k].value & D) && !(entry(writes[k].address) & D))
      return 1;
  return 0;
}

static isakit_outcome translate(struct isakit_state *s, struct access access,
                                u64 *physical) {
  isakit_outcome outcome;
  if (access.kind == LOAD) {
    struct isakit_root_translate_load_args args = {.address = access.address,
                                                   .is_user = access.is_user,
                                                   .is_implicit =
                                                       access.is_implicit};
    struct isakit_root_translate_load_result result;
    outcome = isakit_root_translate_load(s, &args, &result);
    *physical = result.value;
  } else if (access.kind == STORE) {
    struct isakit_root_translate_store_args args = {.address = access.address,
                                                    .is_user = access.is_user,
                                                    .is_implicit =
                                                        access.is_implicit};
    struct isakit_root_translate_store_result result;
    outcome = isakit_root_translate_store(s, &args, &result);
    *physical = result.value;
  } else {
    struct isakit_root_translate_fetch_args args = {.address = access.address,
                                                    .is_user = access.is_user};
    struct isakit_root_translate_fetch_result result;
    outcome = isakit_root_translate_fetch(s, &args, &result);
    *physical = result.value;
  }
  return outcome;
}

int main(void) {
  int wrong = 0, translated = 0, num_codes = 0, seen[32] = {0};
  for (int n = 0; n < 1000000; ++n) {
    seed = next_random();
    struct isakit_state s = {0};
    s.CR0 = 0x80000033 | (u64)percent(80) << 16;
    s.CR3 = next_random() & ADDRESS_BITS;
    s.CR4 = 0x620 | (u64)percent(50) << 20 | (u64)percent(50) << 21;
    s.IA32_EFER = 0x501 | (u64)percent(85) << 11;
    s.RFLAGS = 2 | (u64)percent(30) << 18;
    struct access access = {.kind = next_random() % 3, .is_user = percent(50)};
    access.is_implicit = access.kind != FETCH && !access.is_user && percent(30);
    // A canonical address, apart from some of a fetch.
    access.address = (u64)((long long)(next_random() << 16) >> 16);
    if (access.kind == FETCH && percent(5))
      access.address ^= 1ull << 63;
    num_reads = num_writes = 0;

    u64 physical = 0;
    isakit_outcome outcome = translate(&s, access, &physical);
    struct walk expected = walk(&s, access);
    int is_right = num_reads == expected.num_entries;
    if (expected.error < 0) {
      ++translated;
      is_right &= outcome == ISAKIT_OUTCOME_Retired &&
                  physical == expected.physical &&
                  updates_flags(&expected, access.kind);
    } else {
      num_codes += !seen[expected.error]++;
      is_right &= outcome == ISAKIT_OUTCOME_Exception_X86__Event &&
                  (int)s.payload.X86__Event.vector == expected.vector &&
                  (int)s.payload.X86__Event.error_code == expected.error &&
                  (expected.vector != 14 ||
                   s.payload.X86__Event.linear_address == access.address) &&
                  !sets_dirty();
    }
    if (!is_right && wrong++ < 5)
      printf("kind %d of 0x%llx, user %d, implicit %d: %s, error code 0x%x, "
             "expected 0x%x\n",
             access.kind, access.address, access.is_user, access.is_implicit,
             isakit_outcome_names[outcome],
             (unsigned)s.payload.X86__Event.error_code,
             (unsigned)expected.error);
  }
  printf("%d wrong, %s, %d error codes\n", wrong,
         translated > 100000 ? "many translated" : "few translated", num_codes);
  return wrong != 0;
}
