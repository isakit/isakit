//===- memory.c - Guest memory of the user-mode runtime -------------------===//
//
// The guest address space is a range of the host reserved without access.
// Mapping a guest range makes the host pages readable and writable, so an
// access outside every mapping faults on the host, and the fault handler
// reports it as a guest memory fault.
//
//===----------------------------------------------------------------------===//

#include "user.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

uint8_t *guest_base;

static uint64_t brk_start, brk_current;
static uint64_t mmap_next = GUEST_MMAP_TOP;

static void on_fault(int signal, siginfo_t *info, void *context) {
  (void)signal;
  (void)context;
  uint8_t *address = info->si_addr;
  if (address >= guest_base && address < guest_base + GUEST_SIZE)
    fatal("memory fault at guest address 0x%llx, PC 0x%llx",
          (unsigned long long)(address - guest_base),
          (unsigned long long)guest_state->PC);
  fatal("host memory fault at %p, PC 0x%llx", (void *)address,
        (unsigned long long)guest_state->PC);
}

void memory_init(void) {
  void *base = mmap(NULL, GUEST_SIZE, PROT_NONE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (base == MAP_FAILED)
    fatal("cannot reserve the guest address space");
  guest_base = base;
  struct sigaction action;
  memset(&action, 0, sizeof action);
  action.sa_sigaction = on_fault;
  action.sa_flags = SA_SIGINFO;
  sigaction(SIGSEGV, &action, NULL);
  sigaction(SIGBUS, &action, NULL);
}

void *guest_pointer(uint64_t address, uint64_t size) {
  if (address >= GUEST_SIZE || size > GUEST_SIZE - address)
    fatal("access to guest address 0x%llx outside the address space, PC "
          "0x%llx",
          (unsigned long long)address, (unsigned long long)guest_state->PC);
  return guest_base + address;
}

void guest_map(uint64_t address, uint64_t size) {
  uint64_t start = address & ~(GUEST_PAGE - 1);
  uint64_t end = (address + size + GUEST_PAGE - 1) & ~(GUEST_PAGE - 1);
  if (end > GUEST_SIZE ||
      mprotect(guest_base + start, end - start, PROT_READ | PROT_WRITE) != 0)
    fatal("cannot map guest range 0x%llx to 0x%llx", (unsigned long long)start,
          (unsigned long long)end);
}

// The ranges of the mmap area that are free for reuse, sorted and disjoint.
struct range {
  uint64_t start, end;
};
static struct range free_ranges[4096];
static unsigned free_count;

static uint64_t page_up(uint64_t address) {
  return (address + GUEST_PAGE - 1) & ~(GUEST_PAGE - 1);
}

// Removes [start, end) from the free ranges.
static void free_remove(uint64_t start, uint64_t end) {
  for (unsigned i = 0; i < free_count; ++i) {
    struct range r = free_ranges[i];
    if (r.end <= start || r.start >= end)
      continue;
    if (r.start < start && r.end > end) {
      if (free_count == sizeof free_ranges / sizeof *free_ranges) {
        free_ranges[i].end = start;
        return;
      }
      memmove(free_ranges + i + 2, free_ranges + i + 1,
              (free_count - i - 1) * sizeof *free_ranges);
      free_ranges[i].end = start;
      free_ranges[i + 1] = (struct range){end, r.end};
      ++free_count;
      return;
    }
    if (r.start < start) {
      free_ranges[i].end = start;
    } else if (r.end > end) {
      free_ranges[i].start = end;
    } else {
      memmove(free_ranges + i, free_ranges + i + 1,
              (free_count - i - 1) * sizeof *free_ranges);
      --free_count;
      --i;
    }
  }
}

// Adds [start, end) to the free ranges, merging it with its neighbors. A
// range that does not fit in the table is not reused.
static void free_add(uint64_t start, uint64_t end) {
  free_remove(start, end);
  unsigned i = 0;
  while (i < free_count && free_ranges[i].end < start)
    ++i;
  if (i < free_count && free_ranges[i].end == start) {
    free_ranges[i].end = end;
    if (i + 1 < free_count && free_ranges[i + 1].start == end) {
      free_ranges[i].end = free_ranges[i + 1].end;
      memmove(free_ranges + i + 1, free_ranges + i + 2,
              (free_count - i - 2) * sizeof *free_ranges);
      --free_count;
    }
    return;
  }
  if (i < free_count && free_ranges[i].start == end) {
    free_ranges[i].start = start;
    return;
  }
  if (free_count == sizeof free_ranges / sizeof *free_ranges)
    return;
  memmove(free_ranges + i + 1, free_ranges + i,
          (free_count - i) * sizeof *free_ranges);
  free_ranges[i] = (struct range){start, end};
  ++free_count;
}

int guest_valid(uint64_t address, uint64_t size) {
  return address < GUEST_SIZE && size <= GUEST_SIZE - address;
}

void guest_unmap(uint64_t address, uint64_t size) {
  if (!guest_valid(address, size))
    return;
  uint64_t start = address & ~(GUEST_PAGE - 1);
  uint64_t end = page_up(address + size);
  madvise(guest_base + start, end - start, MADV_DONTNEED);
  mprotect(guest_base + start, end - start, PROT_NONE);
  // Ranges of the mmap area become free for later mappings.
  if (start < mmap_next)
    start = mmap_next;
  if (end > GUEST_MMAP_TOP)
    end = GUEST_MMAP_TOP;
  if (start < end)
    free_add(start, end);
}

void guest_map_fixed(uint64_t address, uint64_t size) {
  uint64_t start = address & ~(GUEST_PAGE - 1);
  uint64_t end = page_up(address + size);
  guest_map(start, end - start);
  free_remove(start, end);
  // A mapping between the break and the mmap area extends the mmap area down
  // to it, and the range above it becomes free, so that later mappings and
  // the break stay clear of it.
  if (start >= brk_current && start < mmap_next) {
    if (end < mmap_next)
      free_add(end, mmap_next);
    mmap_next = start;
  }
}

void guest_zero(uint64_t address, uint64_t size) {
  uint64_t start = address & ~(GUEST_PAGE - 1);
  uint64_t end = page_up(address + size);
  madvise(guest_base + start, end - start, MADV_DONTNEED);
}

void guest_set_brk(uint64_t address) {
  brk_start = brk_current = page_up(address);
}

uint64_t guest_brk(uint64_t address) {
  if (address < brk_start || address >= mmap_next)
    return brk_current;
  uint64_t mapped = page_up(brk_current);
  if (address > mapped)
    guest_map(mapped, address - mapped);
  // The pages above a lower break are released, so that growing the break
  // again gives zeroed memory.
  if (page_up(address) < mapped) {
    madvise(guest_base + page_up(address), mapped - page_up(address),
            MADV_DONTNEED);
    mprotect(guest_base + page_up(address), mapped - page_up(address),
             PROT_NONE);
  }
  brk_current = address;
  return brk_current;
}

uint64_t guest_mmap_anywhere(uint64_t size) {
  if (size == 0 || size > GUEST_SIZE)
    return 0;
  size = page_up(size);
  for (unsigned i = 0; i < free_count; ++i) {
    if (free_ranges[i].end - free_ranges[i].start < size)
      continue;
    uint64_t at = free_ranges[i].start;
    free_remove(at, at + size);
    guest_map(at, size);
    return at;
  }
  // The mmap area grows down towards the break, keeping 1 GiB between them.
  uint64_t floor = brk_current + (UINT64_C(1) << 30);
  if (mmap_next < floor || mmap_next - floor < size)
    return 0;
  mmap_next -= size;
  guest_map(mmap_next, size);
  return mmap_next;
}
