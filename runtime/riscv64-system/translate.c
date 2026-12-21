//===- translate.c - Address translation of the RISC-V system runtime -----===//
//
// Translates virtual addresses with the translation roots of the model, and
// caches the translation of each page for each kind of access. A translation
// sets the accessed and dirty bits that its kind of access needs, so the
// first store to a page walks the page table even after a load from it. A
// cached translation holds until a CSR that translation depends on changes or
// the hart flushes its TLB.
//
//===----------------------------------------------------------------------===//

#include "system.h"

#include <string.h>

#define TLB_ENTRIES 1024
#define ACCESS_KINDS 8

#define MSTATUS_SUM_SHIFT 18
#define TLB_VALID 0x100

// The tag of an entry holds the page number, the context that the translation
// depends on, and whether the entry is valid.
struct entry {
  uint64_t tag;
  uint64_t page;
  // The host address of the page, or null when it is not RAM.
  uint8_t *host;
};

static struct entry tlb[ACCESS_KINDS][TLB_ENTRIES];
static uint64_t tlb_satp, tlb_menvcfg, tlb_senvcfg;

void tlb_flush(void) { memset(tlb, 0, sizeof tlb); }

void tlb_check(struct isakit_state *s) {
  if (s->satp == tlb_satp && s->menvcfg.bits == tlb_menvcfg &&
      s->senvcfg.bits == tlb_senvcfg)
    return;
  tlb_satp = (uint64_t)s->satp;
  tlb_menvcfg = (uint64_t)s->menvcfg.bits;
  tlb_senvcfg = (uint64_t)s->senvcfg.bits;
  tlb_flush();
}

// The context of a translation is the privilege of the access, the privilege
// of the hart, and the SUM and MXR bits of mstatus.
static uint64_t tag_of(struct isakit_state *s, uint64_t address,
                       isakit_e_Privilege privilege) {
  uint64_t sum_mxr = (uint64_t)s->mstatus.bits >> MSTATUS_SUM_SHIFT & 3;
  return (address & ~(PAGE_SIZE - 1)) | TLB_VALID | sum_mxr << 6 |
         (uint64_t)s->cur_privilege << 3 | (uint64_t)privilege;
}

static struct entry *entry_of(unsigned kind, uint64_t address) {
  return &tlb[kind][address / PAGE_SIZE % TLB_ENTRIES];
}

static void fill(struct entry *e, uint64_t tag, uint64_t physical) {
  e->tag = tag;
  e->page = physical & ~(PAGE_SIZE - 1);
  e->host = ram_pointer(e->page, PAGE_SIZE);
}

static void check(isakit_outcome outcome) {
  if (outcome != ISAKIT_OUTCOME_Retired)
    fatal("outcome %s of an address translation",
          isakit_outcome_names[outcome]);
}

const void *fetch_pointer(struct isakit_state *s, uint64_t address) {
  uint64_t tag = tag_of(s, address, s->cur_privilege);
  struct entry *e = entry_of(ISAKIT_MemoryAccessType_InstructionFetch, address);
  if (e->tag != tag) {
    struct isakit_root_translate_fetch_args a = {
        .p = s->cur_privilege, .gva_Virtaddr = address};
    struct isakit_root_translate_fetch_result r = {};
    check(isakit_root_translate_fetch(s, &a, &r));
    if (r.tag != ISAKIT_result_Ok) {
      last_trap.cause =
          r.Err_0_trap_tag == ISAKIT_ExceptionType_E_Fetch_Page_Fault
              ? CAUSE_FETCH_PAGE_FAULT
              : CAUSE_FETCH_ACCESS_FAULT;
      last_trap.value = (uint64_t)r.Err_0_excinfo;
      return NULL;
    }
    fill(e, tag, (uint64_t)r.Ok_0_Physaddr);
  }
  if (!e->host) {
    last_trap.cause = CAUSE_FETCH_ACCESS_FAULT;
    last_trap.value = address;
    return NULL;
  }
  return e->host + address % PAGE_SIZE;
}

// Calls the translation root of a kind of access and converts its result to
// that of the cut, whose exceptions carry no field that only a hypervisor
// sets.
#define TRANSLATE(name, ...)                                                   \
  do {                                                                         \
    struct isakit_root_translate_##name##_args a = {                           \
        .p = a2, .gva_Virtaddr = a0.Virtaddr __VA_OPT__(, ) __VA_ARGS__};      \
    struct isakit_root_translate_##name##_result r = {};                       \
    check(isakit_root_translate_##name(s, &a, &r));                            \
    result.tag = r.tag;                                                        \
    if (r.tag == ISAKIT_result_Ok) {                                           \
      result.Ok.f0.Physaddr = r.Ok_0_Physaddr;                                 \
      result.Ok.f1 = r.Ok_1;                                                   \
    } else {                                                                   \
      result.Err.f0.trap.tag = r.Err_0_trap_tag;                               \
      result.Err.f0.excinfo = r.Err_0_excinfo;                                 \
      result.Err.f0.excinfo2.tag = ISAKIT_option_None;                         \
      result.Err.f0.excinst.tag = ISAKIT_option_None;                          \
      result.Err.f0.ext.tag = ISAKIT_option_None;                              \
    }                                                                          \
  } while (0)

// The arguments are the virtual address, the access, and its privilege, and
// the result is the physical address and the page-based memory type, or the
// exception.
ISAKIT_CUT_translateAddr {
  typeof(isakit_cut_translateAddr(s, a0, a1, a2)) result = {};
  uint64_t address = (uint64_t)a0.Virtaddr;
  uint64_t tag = tag_of(s, address, a2);
  struct entry *e = entry_of(a1.tag, address);
  if (e->tag == tag) {
    result.tag = ISAKIT_result_Ok;
    result.Ok.f0.Physaddr = e->page + address % PAGE_SIZE;
    result.Ok.f1 = ISAKIT_page_based_mem_type_PBMT_PMA;
    return result;
  }
  switch (a1.tag) {
  case ISAKIT_MemoryAccessType_Load:
    TRANSLATE(load);
    break;
  case ISAKIT_MemoryAccessType_Store:
    TRANSLATE(store);
    break;
  case ISAKIT_MemoryAccessType_LoadReserved:
    TRANSLATE(load_reserved);
    break;
  case ISAKIT_MemoryAccessType_StoreConditional:
    TRANSLATE(store_conditional);
    break;
  case ISAKIT_MemoryAccessType_Atomic:
    TRANSLATE(atomic);
    break;
  case ISAKIT_MemoryAccessType_CacheAccess:
    // The permissions depend on the operation, so the result is not cached.
    TRANSLATE(cache, .access_CacheAccess_tag = a1.CacheAccess.tag,
              .access_CacheAccess_CB_prefetch = a1.CacheAccess.CB_prefetch);
    return result;
  default:
    fatal("translation of an access of kind %u", (unsigned)a1.tag);
  }
  if (result.tag == ISAKIT_result_Ok) {
    if (result.Ok.f1 != ISAKIT_page_based_mem_type_PBMT_PMA)
      fatal("a page with a memory type of its own");
    fill(e, tag, (uint64_t)result.Ok.f0.Physaddr);
  }
  return result;
}

// The cache above stands for the TLB of the model, which never hits.
ISAKIT_CUT_lookup_TLB {
  (void)s, (void)a0, (void)a1, (void)a2, (void)a3, (void)a4;
  typeof(isakit_cut_lookup_TLB(s, a0, a1, a2, a3, a4)) r = {};
  r.tag = ISAKIT_option_None;
  return r;
}

ISAKIT_CUT_add_to_TLB {
  (void)s, (void)a0, (void)a1, (void)a2, (void)a3, (void)a4, (void)a5;
  (void)a6, (void)a7, (void)a8, (void)a9, (void)a10;
  return (typeof(isakit_cut_add_to_TLB(s, a0, a1, a2, a3, a4, a5, a6, a7, a8,
                                       a9, a10))){};
}

ISAKIT_CUT_write_TLB {
  (void)s, (void)a0, (void)a1;
  return (typeof(isakit_cut_write_TLB(s, a0, a1))){};
}

#ifdef ISAKIT_CUT_flush_TLB
// A flush of some addresses or address spaces flushes every one.
ISAKIT_CUT_flush_TLB {
  (void)s, (void)a0, (void)a1, (void)a2, (void)a3;
  tlb_flush();
  return (typeof(isakit_cut_flush_TLB(s, a0, a1, a2, a3))){};
}
#endif
