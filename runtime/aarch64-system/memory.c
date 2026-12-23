//===- memory.c - Memory of the AArch64 system runtime --------------------===//
//
// Translates virtual addresses with the translation roots of the model, and
// caches the translation of each page for each kind of access. A cached
// translation holds until a register that translation depends on changes or
// the processor invalidates its TLB entries.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#include <string.h>

#define TLB_ENTRIES 1024
#define TLB_VALID 0x100

// The bit of a translated address that tells the Secure address space.
#define SECURE_BIT 63

// The kinds of accesses whose permissions or faults differ. A misaligned
// access faults on Device memory, where an aligned one does not.
enum kind {
  FETCH,
  LOAD,
  STORE,
  LOAD_MISALIGNED,
  STORE_MISALIGNED,
  ATOMIC,
  ZERO,
  KINDS
};

// The tag of an entry holds the page number, the Exception level whose
// permissions apply, and whether the entry is valid.
struct entry {
  uint64_t tag;
  uint64_t page;
  // Whether the page is in the Secure address space.
  bool secure;
  // The host address of the page, or null when it is not memory.
  uint8_t *host;
};

static struct entry tlb[KINDS][TLB_ENTRIES];

// Whether some entry of the lower and of the upper half of the address space
// is a page of a larger block, which an invalidation of any address in the
// block has to discard.
static int has_blocks[2];

int walk_found_block;

// The exclusive monitor marks a virtual address, whose physical address may be
// another one after these.
void tlb_flush(void) {
  monitor_clear();
  memset(tlb, 0, sizeof tlb);
  has_blocks[0] = has_blocks[1] = 0;
}

void tlb_flush_page(uint64_t address) {
  monitor_clear();
  if (has_blocks[address >> 55 & 1]) {
    tlb_flush();
    return;
  }
  for (unsigned kind = 0; kind < KINDS; ++kind)
    tlb[kind][address / PAGE_SIZE % TLB_ENTRIES].tag = 0;
}

void tlb_check(struct isakit_state *s) {
  // The registers that translation depends on.
  const isakit_b128 now[] = {
      s->TTBR0_EL1, s->TTBR1_EL1, s->TCR_EL1,   s->SCTLR_EL1, s->MAIR_EL1,
#ifdef HAVE_EL2
      s->TTBR0_EL2, s->TCR_EL2,   s->SCTLR_EL2, s->MAIR_EL2,  s->HCR_EL2,
      s->VTTBR_EL2, s->VTCR_EL2,
#endif
#ifdef HAVE_EL3
      s->SCR_EL3,   s->TTBR0_EL3, s->TCR_EL3,   s->SCTLR_EL3, s->MAIR_EL3,
#endif
  };
  static isakit_b128 last[sizeof now / sizeof *now];
  if (!memcmp(now, last, sizeof now))
    return;
  memcpy(last, now, sizeof now);
  tlb_flush();
}

// Raises the exception of a root that ended with one.
static void check(isakit_outcome outcome) {
  if (outcome == ISAKIT_OUTCOME_Cut_AArch64_TakeException)
    raise_exception();
  if (outcome != ISAKIT_OUTCOME_Retired)
    fatal("outcome %s of an address translation",
          isakit_outcome_names[outcome]);
}

// Calls the translation root of a kind of access.
#define TRANSLATE(name, ...)                                                   \
  ({                                                                           \
    struct isakit_root_translate_##name##_args a = {.address = address,        \
                                                    __VA_ARGS__};              \
    struct isakit_root_translate_##name##_result r = {};                       \
    check(isakit_root_translate_##name(s, &a, &r));                            \
    (uint64_t) r.value;                                                        \
  })

void *memory_pointer(uint64_t address, uint64_t size, bool secure) {
#ifdef HAVE_EL3
  if (address < RAM_BASE && !secure)
    return NULL;
#endif
  (void)secure;
  return ram_pointer(address, size);
}

static struct entry *entry_of(enum kind kind, uint64_t address) {
  return &tlb[kind][address / PAGE_SIZE % TLB_ENTRIES];
}

static uint64_t tag_of(uint64_t address, unsigned el) {
  return (address & ~(PAGE_SIZE - 1)) | TLB_VALID | el;
}

static struct entry *fill(struct entry *e, uint64_t tag, uint64_t physical) {
  e->tag = tag;
  e->secure = physical >> SECURE_BIT;
  e->page = physical & ~(UINT64_C(1) << SECURE_BIT) & ~(PAGE_SIZE - 1);
  e->host = memory_pointer(e->page, PAGE_SIZE, e->secure);
  if (walk_found_block)
    has_blocks[tag >> 55 & 1] = 1;
  walk_found_block = 0;
  return e;
}

static struct entry *load_entry(struct isakit_state *s, uint64_t address,
                                unsigned size, struct access access) {
  enum kind kind = access.aligned ? LOAD : LOAD_MISALIGNED;
  uint64_t tag = tag_of(address, access.el);
  struct entry *e = entry_of(kind, address);
  // An access that has to be aligned faults whatever its page is.
  if (e->tag == tag &&
      (access.aligned || !(access.exclusive || access.ordered)))
    return e;
  uint64_t physical;
  if (access.exclusive)
    physical = TRANSLATE(load_exclusive, .aligned = access.aligned);
  else if (access.ordered)
    physical = TRANSLATE(load_acquire, .aligned = access.aligned, .size = size);
  else
    physical = TRANSLATE(load, .aligned = access.aligned,
                         .privileged = access.el == s->PSTATE.EL);
  return fill(e, tag, physical);
}

static struct entry *store_entry(struct isakit_state *s, uint64_t address,
                                 unsigned size, struct access access) {
  enum kind kind = access.aligned ? STORE : STORE_MISALIGNED;
  uint64_t tag = tag_of(address, access.el);
  struct entry *e = entry_of(kind, address);
  if (e->tag == tag &&
      (access.aligned || !(access.exclusive || access.ordered)))
    return e;
  uint64_t physical;
  if (access.exclusive)
    physical = TRANSLATE(store_exclusive, .aligned = access.aligned);
  else if (access.ordered)
    physical =
        TRANSLATE(store_release, .aligned = access.aligned, .size = size);
  else
    physical = TRANSLATE(store, .aligned = access.aligned,
                         .privileged = access.el == s->PSTATE.EL);
  return fill(e, tag, physical);
}

static _Noreturn void abort_load(struct isakit_state *s, uint64_t address) {
  struct isakit_root_external_abort_load_args a = {.address = address};
  check(isakit_root_external_abort_load(s, &a, 0));
  fatal("an external abort without an exception");
}

static _Noreturn void abort_store(struct isakit_state *s, uint64_t address) {
  struct isakit_root_external_abort_store_args a = {.address = address};
  check(isakit_root_external_abort_store(s, &a, 0));
  fatal("an external abort without an exception");
}

uint32_t fetch(struct isakit_state *s, uint64_t address) {
  uint64_t tag = tag_of(address, (unsigned)s->PSTATE.EL);
  struct entry *e = entry_of(FETCH, address);
  if (__builtin_expect(e->tag != tag || address % 4, 0))
    fill(e, tag, TRANSLATE(fetch));
  if (!e->host) {
    struct isakit_root_external_abort_fetch_args a = {.address = address};
    check(isakit_root_external_abort_fetch(s, &a, 0));
  }
  uint32_t instr;
  memcpy(&instr, e->host + address % PAGE_SIZE, 4);
  return instr;
}

// Reads or writes a device, a pair of registers as two accesses.
static void load_device(struct isakit_state *s, uint8_t *to,
                        const struct entry *e, uint64_t address,
                        unsigned size) {
  uint64_t physical = e->page + address % PAGE_SIZE;
  for (unsigned i = 0, part; i < size; i += part) {
    part = size - i < 8 ? size - i : 8;
    uint64_t value;
    if (!device_read(physical + i, part, e->secure, &value))
      abort_load(s, address + i);
    memcpy(to + i, &value, part);
  }
}

static void store_device(struct isakit_state *s, const uint8_t *from,
                         const struct entry *e, uint64_t address,
                         unsigned size) {
  uint64_t physical = e->page + address % PAGE_SIZE;
  for (unsigned i = 0, part; i < size; i += part) {
    part = size - i < 8 ? size - i : 8;
    uint64_t value = 0;
    memcpy(&value, from + i, part);
    if (!device_write(physical + i, part, e->secure, value))
      abort_store(s, address + i);
  }
}

// The size of the part of an access that is on the page of its first byte.
static unsigned first_part(uint64_t address, unsigned size) {
  uint64_t left = PAGE_SIZE - address % PAGE_SIZE;
  return size <= left ? size : (unsigned)left;
}

void load(struct isakit_state *s, void *to, uint64_t address, unsigned size,
          struct access access) {
  struct entry *e = load_entry(s, address, size, access);
  unsigned first = first_part(address, size);
  uint64_t offset = address % PAGE_SIZE;
  if (__builtin_expect(first == size && e->host, 1)) {
    memcpy(to, e->host + offset, size);
    return;
  }
  struct entry *second =
      first < size ? load_entry(s, address + first, size, access) : NULL;
  if (e->host)
    memcpy(to, e->host + offset, first);
  else
    load_device(s, to, e, address, first);
  if (!second)
    return;
  if (second->host)
    memcpy((uint8_t *)to + first, second->host, size - first);
  else
    load_device(s, (uint8_t *)to + first, second, address + first,
                size - first);
}

void store(struct isakit_state *s, const void *from, uint64_t address,
           unsigned size, struct access access) {
  struct entry *e = store_entry(s, address, size, access);
  unsigned first = first_part(address, size);
  uint64_t offset = address % PAGE_SIZE;
  if (__builtin_expect(first == size && e->host, 1)) {
    memcpy(e->host + offset, from, size);
    return;
  }
  struct entry *second =
      first < size ? store_entry(s, address + first, size, access) : NULL;
  if (e->host)
    memcpy(e->host + offset, from, first);
  else
    store_device(s, from, e, address, first);
  if (!second)
    return;
  if (second->host)
    memcpy(second->host, (const uint8_t *)from + first, size - first);
  else
    store_device(s, (const uint8_t *)from + first, second, address + first,
                 size - first);
}

void check_store(struct isakit_state *s, uint64_t address, unsigned size,
                 struct access access) {
  store_entry(s, address, size, access);
}

void *atomic_pointer(struct isakit_state *s, uint64_t address,
                     struct access access) {
  uint64_t tag = tag_of(address, access.el);
  struct entry *e = entry_of(ATOMIC, address);
  if (e->tag != tag || !access.aligned)
    fill(e, tag, TRANSLATE(atomic, .aligned = access.aligned));
  // No device has atomic operations, whose read comes first.
  if (!e->host)
    abort_load(s, address);
  return e->host + address % PAGE_SIZE;
}

void *zero_pointer(struct isakit_state *s, uint64_t operand, uint64_t address,
                   struct access access) {
  uint64_t tag = tag_of(address, access.el);
  struct entry *e = entry_of(ZERO, address);
  if (e->tag != tag)
    fill(e, tag, TRANSLATE(zero, .register_ = operand));
  if (!e->host)
    abort_store(s, operand);
  return e->host + address % PAGE_SIZE;
}
