//===- memory.c - Memory of the x86-64 system runtime ---------------------===//
//
// Translates linear addresses with the translation roots of the model, and
// caches the translation of each page for each kind of access. The first store
// to a page walks the paging structures even after a load from it, and sets the
// dirty flag. A cached translation holds until a register that translation
// depends on changes or the processor invalidates it.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#include "../x86_64/decode.h"

#include <string.h>

#define TLB_ENTRIES 1024

#define CR0_WP (UINT64_C(1) << 16)
#define CR4_PGE (UINT64_C(1) << 7)
#define EFER_NXE (UINT64_C(1) << 11)
#define RFLAGS_AC_SHIFT 18
#define ENTRY_GLOBAL (UINT64_C(1) << 8)

// The bits of a tag below the page number: whether the entry is valid, the mode
// of the access, and RFLAGS.AC, on which the access of a supervisor depends.
#define TAG_VALID 1
#define TAG_MODE_SHIFT 1
#define TAG_AC_SHIFT 3

struct entry {
  uint64_t tag;
  uint64_t page;
  // The host address of the page, or null when it is not RAM.
  uint8_t *host;
  bool global;
};

static struct entry tlb[KINDS][TLB_ENTRIES];

// Whether some entry of the lower and of the upper half of the address space is
// a part of a larger page, which an invalidation of any address in the page has
// to discard.
static bool has_large[2];

// The last entry of a paging structure that a walk has read, and the number of
// them.
static uint64_t walk_entry;
static unsigned walk_length;

uint64_t read_entry(uint64_t address) {
  const void *ram = ram_pointer(address, 8);
  walk_entry = UINT64_MAX;
  if (ram)
    memcpy(&walk_entry, ram, 8);
  ++walk_length;
  return walk_entry;
}

void tlb_flush(bool global) {
  if (global) {
    memset(tlb, 0, sizeof tlb);
    has_large[0] = has_large[1] = false;
    return;
  }
  for (unsigned kind = 0; kind < KINDS; ++kind)
    for (unsigned i = 0; i < TLB_ENTRIES; ++i)
      if (!tlb[kind][i].global)
        tlb[kind][i].tag = 0;
}

void tlb_flush_page(uint64_t address) {
  if (has_large[address >> 63]) {
    tlb_flush(true);
    return;
  }
  for (unsigned kind = 0; kind < KINDS; ++kind)
    tlb[kind][address / PAGE_SIZE % TLB_ENTRIES].tag = 0;
}

void tlb_check(struct isakit_state *s) {
  static uint64_t last_cr0, last_cr4, last_efer;
  uint64_t cr0 = (uint64_t)s->CR0 & CR0_WP, cr4 = (uint64_t)s->CR4,
           efer = (uint64_t)s->IA32_EFER & EFER_NXE;
  if (__builtin_expect(cr0 == last_cr0 && cr4 == last_cr4 && efer == last_efer,
                       1))
    return;
  last_cr0 = cr0;
  last_cr4 = cr4;
  last_efer = efer;
  tlb_flush(true);
}

// Calls the translation root of a kind of access.
#define TRANSLATE(name, ...)                                                   \
  ({                                                                           \
    struct isakit_root_translate_##name##_args a = {                           \
        .address = address,                                                    \
        .is_user = (mode & AS_USER) != 0 __VA_OPT__(, ) __VA_ARGS__};          \
    struct isakit_root_translate_##name##_result r = {};                       \
    if (take_event(isakit_root_translate_##name(s, &a, &r)))                   \
      return NULL;                                                             \
    (uint64_t) r.value;                                                        \
  })

// Returns the entry of a page, or null with the exception in `event`.
static struct entry *entry_of(struct isakit_state *s, uint64_t address,
                              enum kind kind, unsigned mode) {
  uint64_t ac = (uint64_t)s->RFLAGS >> RFLAGS_AC_SHIFT & 1;
  uint64_t tag = (address & ~(PAGE_SIZE - 1)) | ac << TAG_AC_SHIFT |
                 mode << TAG_MODE_SHIFT | TAG_VALID;
  struct entry *e = &tlb[kind][address / PAGE_SIZE % TLB_ENTRIES];
  if (__builtin_expect(e->tag == tag, 1))
    return e;
  walk_length = 0;
  uint64_t physical;
  if (kind == FETCH)
    physical = TRANSLATE(fetch);
  else if (kind == LOAD)
    physical = TRANSLATE(load, .is_implicit = (mode & IMPLICIT) != 0);
  else
    physical = TRANSLATE(store, .is_implicit = (mode & IMPLICIT) != 0);
  if (walk_length < 4)
    has_large[address >> 63] = true;
  e->tag = tag;
  e->page = physical & ~(PAGE_SIZE - 1);
  e->host = ram_pointer(e->page, PAGE_SIZE);
  e->global = (s->CR4 & CR4_PGE) && (walk_entry & ENTRY_GLOBAL);
  return e;
}

// The size of the part of an access that is on the page of its first byte.
static unsigned first_part(uint64_t address, unsigned size) {
  uint64_t left = PAGE_SIZE - address % PAGE_SIZE;
  return size <= left ? size : (unsigned)left;
}

// Copies from a page, whose bytes read as ones outside the RAM.
static void copy_from(void *to, const struct entry *e, uint64_t offset,
                      unsigned size) {
  if (e->host)
    memcpy(to, e->host + offset, size);
  else
    memset(to, 0xff, size);
}

const uint8_t *fetch(struct isakit_state *s, uint64_t address) {
  static uint8_t bytes[MAX_LENGTH];
  unsigned mode = s->CPL == 3 ? AS_USER : AS_SUPERVISOR;
  const struct entry *e = entry_of(s, address, FETCH, mode);
  if (!e)
    return NULL;
  uint64_t offset = address % PAGE_SIZE;
  unsigned first = first_part(address, MAX_LENGTH);
  if (__builtin_expect(first == MAX_LENGTH && e->host, 1))
    return e->host + offset;
  copy_from(bytes, e, offset, first);
  if (first == MAX_LENGTH)
    return bytes;
  memset(bytes + first, 0, MAX_LENGTH - first);
  // An instruction that ends on the first page does not need the second one.
  if (instruction_length(bytes) <= first)
    return bytes;
  e = entry_of(s, address + first, FETCH, mode);
  if (!e)
    return NULL;
  copy_from(bytes + first, e, 0, MAX_LENGTH - first);
  return bytes;
}

// The entries of the pages of an access.
struct pages {
  struct entry *first, *second;
};

static struct pages pages_of(struct isakit_state *s, uint64_t address,
                             unsigned size, enum kind kind, unsigned mode) {
  struct pages p = {.first = entry_of(s, address, kind, mode)};
  if (!p.first)
    raise_event();
  unsigned first = first_part(address, size);
  if (first < size && !(p.second = entry_of(s, address + first, kind, mode)))
    raise_event();
  return p;
}

void load(struct isakit_state *s, void *to, uint64_t address, unsigned size,
          enum kind kind, unsigned mode) {
  struct pages p = pages_of(s, address, size, kind, mode);
  uint64_t offset = address % PAGE_SIZE;
  if (__builtin_expect(!p.second && p.first->host, 1)) {
    memcpy(to, p.first->host + offset, size);
    return;
  }
  unsigned first = first_part(address, size);
  copy_from(to, p.first, offset, first);
  if (p.second)
    copy_from((uint8_t *)to + first, p.second, 0, size - first);
}

void store(struct isakit_state *s, const void *from, uint64_t address,
           unsigned size, unsigned mode) {
  struct pages p = pages_of(s, address, size, STORE, mode);
  uint64_t offset = address % PAGE_SIZE;
  unsigned first = first_part(address, size);
  if (p.first->host)
    memcpy(p.first->host + offset, from, first);
  if (p.second && p.second->host)
    memcpy(p.second->host, (const uint8_t *)from + first, size - first);
}

void check_access(struct isakit_state *s, uint64_t address, unsigned size,
                  enum kind kind, unsigned mode) {
  pages_of(s, address, size, kind, mode);
}
