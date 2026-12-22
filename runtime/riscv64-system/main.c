//===- main.c - RISC-V system mode of the C runtime -----------------------===//
//
// Loads a bare-metal RV64 executable into RAM, along with raw images and a
// device tree for an operating system, and runs it in machine mode from its
// entry point, one instruction at a time. The model executes each
// instruction, takes the traps of exceptions and interrupts, and translates
// addresses, and the runtime fetches and decodes instructions, advances the
// timer, and ends the waits of WFI. The only source of time is the count of
// steps, so a run depends only on the program and on the steps at which its
// input arrives.
//
//===----------------------------------------------------------------------===//

#include "system.h"

#include <elf.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef EM_RISCV
#define EM_RISCV 243
#endif

#define DEFAULT_RAM_MIB 256

// The space for the device tree at the end of the RAM.
#define DEVICE_TREE_SIZE (UINT64_C(2) << 20)

// The number of instructions in each tick of the timer.
#define STEPS_PER_TICK 100

// The longest wait of a WFI for the timer, in ticks.
#define WAIT_LIMIT TIMEBASE

// The number of ticks between looks at the input of a terminal.
#define TICKS_PER_POLL 1000

#define OPCODE_SYSTEM 0x73
#define MIE_MTIE (UINT64_C(1) << 7)

// A direct-mapped cache of the roots of instructions, so that an instruction
// is decoded once. An entry is keyed by the instruction, so a store to an
// instruction needs no flush.
static struct {
  uint32_t instr;
  isakit_root_fn root;
} decoded[1 << 16];

struct isakit_state *hart;
int interrupts_changed;
static uint64_t steps;

_Noreturn void fatal(const char *format, ...) {
  fflush(stdout);
  va_list args;
  va_start(args, format);
  fprintf(stderr, "isakit-system: ");
  vfprintf(stderr, format, args);
  va_end(args);
  if (hart)
    fprintf(stderr, " at PC 0x%llx after %llu steps",
            (unsigned long long)hart->PC, (unsigned long long)steps);
  fprintf(stderr, "\n");
  exit(127);
}

// Whether an offset in a file is that of an aligned structure.
static int aligned(uint64_t offset) { return offset % 8 == 0; }

// Returns the address of the symbol tohost, or 0 when the file has none.
static uint64_t find_tohost(const uint8_t *file, uint64_t size) {
  const Elf64_Ehdr *eh = (const Elf64_Ehdr *)file;
  if (eh->e_shoff > size || !aligned(eh->e_shoff) ||
      (uint64_t)eh->e_shnum * sizeof(Elf64_Shdr) > size - eh->e_shoff)
    return 0;
  const Elf64_Shdr *sh = (const Elf64_Shdr *)(file + eh->e_shoff);
  for (unsigned i = 0; i < eh->e_shnum; ++i) {
    if (sh[i].sh_type != SHT_SYMTAB || sh[i].sh_link >= eh->e_shnum)
      continue;
    const Elf64_Shdr *str = &sh[sh[i].sh_link];
    if (sh[i].sh_offset > size || !aligned(sh[i].sh_offset) ||
        sh[i].sh_size > size - sh[i].sh_offset ||
        str->sh_offset > size || str->sh_size > size - str->sh_offset)
      continue;
    const Elf64_Sym *symbols = (const Elf64_Sym *)(file + sh[i].sh_offset);
    const char *names = (const char *)file + str->sh_offset;
    static const char name[] = "tohost";
    for (uint64_t k = 0; k < sh[i].sh_size / sizeof *symbols; ++k)
      if (symbols[k].st_name < str->sh_size &&
          str->sh_size - symbols[k].st_name >= sizeof name &&
          !memcmp(names + symbols[k].st_name, name, sizeof name))
        return symbols[k].st_value;
  }
  return 0;
}

// Returns the physical address of a virtual address in a segment of an
// executable, or the address itself when no segment holds it.
static uint64_t physical_address(const Elf64_Phdr *ph, unsigned count,
                                 uint64_t address) {
  for (unsigned i = 0; i < count; ++i)
    if (ph[i].p_type == PT_LOAD && address - ph[i].p_vaddr < ph[i].p_memsz)
      return address - ph[i].p_vaddr + ph[i].p_paddr;
  return address;
}

// Returns the contents of a file, which may be a pipe, and sets its size.
static uint8_t *read_file(const char *path, uint64_t *size) {
  int fd = open(path, O_RDONLY);
  if (fd < 0)
    fatal("cannot open %s", path);
  uint64_t space = UINT64_C(1) << 20;
  uint8_t *file = malloc(space);
  ssize_t n = 0;
  *size = 0;
  while (file && (n = read(fd, file + *size, space - *size)) > 0) {
    *size += (uint64_t)n;
    if (*size == space)
      file = realloc(file, space *= 2);
  }
  if (!file || n < 0)
    fatal("cannot read %s", path);
  close(fd);
  return file;
}

// The ranges of the RAM that hold a file.
static struct range {
  const char *path;
  uint64_t address, size;
} *loaded;
static size_t loaded_count;

// Returns the host address of a range of the RAM for a part of a file, which
// may not overlap another file.
static void *place(const char *path, uint64_t address, uint64_t size) {
  void *to = ram_pointer(address, size);
  if (!to)
    fatal("%s does not fit in the RAM at 0x%llx", path,
          (unsigned long long)address);
  for (size_t i = 0; i < loaded_count; ++i)
    if (loaded[i].path != path &&
        address < loaded[i].address + loaded[i].size &&
        loaded[i].address < address + size)
      fatal("%s at 0x%llx overlaps %s at 0x%llx", path,
            (unsigned long long)address, loaded[i].path,
            (unsigned long long)loaded[i].address);
  loaded = realloc(loaded, (loaded_count + 1) * sizeof *loaded);
  if (!loaded)
    fatal("cannot load %s", path);
  loaded[loaded_count++] = (struct range){path, address, size};
  return to;
}

// Loads a file at a physical address.
static void load_image(const char *path, uint64_t address) {
  uint64_t size;
  uint8_t *file = read_file(path, &size);
  memcpy(place(path, address, size), file, size);
  free(file);
}

// Loads the segments of an executable at their physical addresses and
// returns the physical address of its entry point. A position-independent
// executable linked below the RAM is loaded relative to the start of the RAM,
// and relocates itself.
static uint64_t load_elf(const char *path) {
  uint64_t size;
  uint8_t *file = read_file(path, &size);
  Elf64_Ehdr *eh = (Elf64_Ehdr *)file;
  if (size < sizeof *eh || memcmp(eh->e_ident, ELFMAG, SELFMAG) ||
      eh->e_ident[EI_CLASS] != ELFCLASS64 || eh->e_machine != EM_RISCV ||
      (eh->e_type != ET_EXEC && eh->e_type != ET_DYN))
    fatal("%s is not an RV64 ELF executable", path);
  if (eh->e_phoff > size || !aligned(eh->e_phoff) ||
      (uint64_t)eh->e_phnum * sizeof(Elf64_Phdr) > size - eh->e_phoff)
    fatal("%s has malformed program headers", path);
  Elf64_Phdr *ph = (Elf64_Phdr *)(file + eh->e_phoff);
  uint64_t lowest = UINT64_MAX;
  for (unsigned i = 0; i < eh->e_phnum; ++i)
    if (ph[i].p_type == PT_LOAD && ph[i].p_paddr < lowest)
      lowest = ph[i].p_paddr;
  uint64_t bias = eh->e_type == ET_DYN && lowest < RAM_BASE ? RAM_BASE : 0;
  for (unsigned i = 0; i < eh->e_phnum; ++i) {
    if (ph[i].p_type != PT_LOAD || !ph[i].p_memsz)
      continue;
    if (ph[i].p_filesz > ph[i].p_memsz ||
        (ph[i].p_filesz && (ph[i].p_offset > size ||
                            ph[i].p_filesz > size - ph[i].p_offset)))
      fatal("%s has a malformed segment", path);
    memcpy(place(path, bias + ph[i].p_paddr, ph[i].p_memsz),
           file + ph[i].p_offset, ph[i].p_filesz);
  }
  uint64_t tohost = find_tohost(file, size);
  if (tohost) {
    tohost = bias + physical_address(ph, eh->e_phnum, tohost);
    if (!aligned(tohost) || !ram_pointer(tohost, 8))
      fatal("%s has the symbol tohost at 0x%llx, which is not a word of RAM",
            path, (unsigned long long)tohost);
    htif_init(tohost);
  }
  uint64_t entry = bias + physical_address(ph, eh->e_phnum, eh->e_entry);
  free(file);
  return entry;
}

// Whether the counters of cycles and of retired instructions count at the
// privilege of the hart.
static int counts_cycle, counts_instret;

// Updates what the runtime derives from the CSRs and the privilege, after an
// instruction or a trap that may have changed them.
static void csrs_changed(struct isakit_state *s) {
  interrupts_changed = 1;
  tlb_check(s);
  struct isakit_root_counts_cycle_result cycle = {};
  struct isakit_root_counts_instret_result instret = {};
  if (isakit_root_counts_cycle(
          s, &(struct isakit_root_counts_cycle_args){.priv = s->cur_privilege},
          &cycle) != ISAKIT_OUTCOME_Retired ||
      isakit_root_counts_instret(
          s,
          &(struct isakit_root_counts_instret_args){.priv = s->cur_privilege},
          &instret) != ISAKIT_OUTCOME_Retired)
    fatal("the conditions of the counters failed");
  counts_cycle = (int)cycle.value;
  counts_instret = (int)instret.value;
}

// Whether the runtime reports each trap.
static int trace_traps;

// Reports a trap from the address `from`, which the hart has taken.
static void trace(struct isakit_state *s, const char *kind, uint64_t from) {
  int machine = s->cur_privilege == ISAKIT_Privilege_Machine;
  fprintf(stderr,
          "isakit-system: %s %llu, value 0x%llx, from 0x%llx to 0x%llx in %s "
          "mode at step %llu\n",
          kind,
          (unsigned long long)((uint64_t)(machine ? s->mcause.bits
                                                  : s->scause.bits) &
                               INT64_MAX),
          (unsigned long long)(machine ? s->mtval : s->stval),
          (unsigned long long)from, (unsigned long long)s->PC,
          machine ? "machine" : "supervisor", (unsigned long long)steps);
}

// Takes the trap of the exception in last_trap.
static void take_exception(struct isakit_state *s) {
  uint64_t from = (uint64_t)s->PC;
  struct isakit_root_take_exception_args a = {.code = last_trap.cause,
                                              .value = last_trap.value};
  struct isakit_root_take_exception_result r = {};
  isakit_outcome outcome = isakit_root_take_exception(s, &a, &r);
  if (outcome != ISAKIT_OUTCOME_Retired)
    fatal("outcome %s of the trap of exception %u",
          isakit_outcome_names[outcome], last_trap.cause);
  if (trace_traps)
    trace(s, "exception", from);
  csrs_changed(s);
}

// Takes the next interrupt, if the hart takes one.
static void take_interrupt(struct isakit_state *s) {
  uint64_t from = (uint64_t)s->PC;
  isakit_outcome outcome = isakit_root_take_interrupt(s, 0);
  if (outcome == ISAKIT_OUTCOME_Cut_isakit_unretired) {
    interrupts_changed = 0;
    return;
  }
  if (outcome != ISAKIT_OUTCOME_Retired)
    fatal("outcome %s of an interrupt", isakit_outcome_names[outcome]);
  if (trace_traps)
    trace(s, "interrupt", from);
  csrs_changed(s);
}

// Ends the wait of a WFI. When no enabled interrupt is pending and the hart
// enables that of the timer, first advances the timer to it, within the limit
// of a wait.
static isakit_outcome end_wait(struct isakit_state *s, uint32_t instr) {
  if (!(s->mip.bits & s->mie.bits) && ((uint64_t)s->mie.bits & MIE_MTIE) &&
      s->mtime < s->mtimecmp) {
    uint64_t ticks = (uint64_t)(s->mtimecmp - s->mtime);
    if (ticks > WAIT_LIMIT)
      ticks = WAIT_LIMIT;
    s->mtime += ticks;
    console_wait(ticks, (uint64_t)s->mtime);
  }
  struct isakit_root_end_wfi_args a = {.bits = instr};
  struct isakit_root_end_wfi_result r = {};
  return isakit_root_end_wfi(s, &a, &r);
}

// Fetches the instruction at the PC, a halfword or two that may be on
// different pages. Returns whether the fetch succeeded, and otherwise leaves
// its exception in last_trap.
static int fetch(struct isakit_state *s, uint32_t *instr) {
  uint64_t pc = (uint64_t)s->PC;
  const void *p = fetch_pointer(s, pc);
  if (!p)
    return 0;
  uint16_t low, high;
  memcpy(&low, p, 2);
  *instr = low;
  if ((low & 3) != 3)
    return 1;
  p = pc % PAGE_SIZE == PAGE_SIZE - 2 ? fetch_pointer(s, pc + 2)
                                      : (const uint8_t *)p + 2;
  if (!p)
    return 0;
  memcpy(&high, p, 2);
  *instr |= (uint32_t)high << 16;
  return 1;
}

// Executes one instruction, or takes the trap of its exception.
static void step(struct isakit_state *s) {
  uint32_t instr;
  if (!fetch(s, &instr)) {
    take_exception(s);
    return;
  }
  unsigned slot = (instr * UINT32_C(2654435761)) >> 16;
  if (!decoded[slot].root || decoded[slot].instr != instr) {
    decoded[slot].instr = instr;
    decoded[slot].root = isakit_decode(instr);
  }
#ifdef ISAKIT_STATE_minstret_increment
  s->minstret_increment = counts_instret;
#endif
  isakit_outcome outcome = ISAKIT_OUTCOME_Undecoded;
  if (decoded[slot].root)
    outcome = decoded[slot].root(s, instr);
#ifdef ISAKIT_OUTCOME_Cut_isakit_wait
  if (outcome == ISAKIT_OUTCOME_Cut_isakit_wait)
    outcome = end_wait(s, instr);
#endif
  switch (outcome) {
  case ISAKIT_OUTCOME_Retired:
#if defined(ISAKIT_STATE_minstret) && defined(ISAKIT_STATE_minstret_increment)
    if (s->minstret_increment)
      ++s->minstret;
#endif
    if ((instr & 0x7f) == OPCODE_SYSTEM)
      csrs_changed(s);
    return;
  case ISAKIT_OUTCOME_Cut_isakit_trap:
    take_exception(s);
    return;
  case ISAKIT_OUTCOME_Undecoded:
    last_trap.cause = CAUSE_ILLEGAL_INSTRUCTION;
    last_trap.value = instr;
    take_exception(s);
    return;
  default:
    fatal("outcome %s of the instruction 0x%08x",
          isakit_outcome_names[outcome], instr);
  }
}

static struct timespec start;

static void report(void) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  double elapsed = (double)(now.tv_sec - start.tv_sec) +
                   (double)(now.tv_nsec - start.tv_nsec) * 1e-9;
  fprintf(stderr, "isakit-system: %llu steps, %.2f MIPS\n",
          (unsigned long long)steps, (double)steps / elapsed * 1e-6);
}

static _Noreturn void usage(const char *program) {
  fprintf(stderr,
          "usage: %s [options] program\n"
          "  -d FILE       device tree, whose address the program gets in a1\n"
          "  -l ADDR:FILE  load a raw image at a physical address\n"
          "  -m MIB        size of the RAM, %d by default\n"
          "  -n STEPS      stop with an error after this many steps\n"
          "  -t            report each trap\n",
          program, DEFAULT_RAM_MIB);
  exit(2);
}

static uint64_t number(const char *program, const char *text) {
  char *end;
  uint64_t value = strtoull(text, &end, 0);
  if (*end || !value)
    usage(program);
  return value;
}

// Loads the image of an option of the form ADDR:FILE.
static void load_option(const char *program, const char *text) {
  char *end;
  uint64_t address = strtoull(text, &end, 0);
  if (end == text || *end != ':')
    usage(program);
  load_image(end + 1, address);
}

int main(int argc, char **argv) {
  uint64_t ram_mib = DEFAULT_RAM_MIB, limit = UINT64_MAX;
  const char *device_tree = NULL;
  const char **images = calloc((size_t)argc, sizeof *images);
  unsigned image_count = 0;
  int option;
  while ((option = getopt(argc, argv, "+d:l:m:n:t")) != -1) {
    if (option == 'd')
      device_tree = optarg;
    else if (option == 'l')
      images[image_count++] = optarg;
    else if (option == 'm')
      ram_mib = number(argv[0], optarg);
    else if (option == 'n')
      limit = number(argv[0], optarg);
    else if (option == 't')
      trace_traps = 1;
    else
      usage(argv[0]);
  }
  if (optind + 1 != argc)
    usage(argv[0]);
  ram_init(ram_mib << 20);
  static struct isakit_state state;
  state.pc_reset_address = load_elf(argv[optind]);
  for (unsigned i = 0; i < image_count; ++i)
    load_option(argv[0], images[i]);
  free(images);
  // The boot protocol passes the hart ID in a0 and the device tree in a1.
  if (device_tree) {
    state.x11 = RAM_BASE + (ram_mib << 20) - DEVICE_TREE_SIZE;
    load_image(device_tree, (uint64_t)state.x11);
  }
  hart = &state;
  isakit_outcome outcome = isakit_root_hart_reset(&state, 0);
  if (outcome != ISAKIT_OUTCOME_Retired)
    fatal("outcome %s of the reset", isakit_outcome_names[outcome]);
  csrs_changed(&state);
  console_init();

  if (getenv("ISAKIT_STATS")) {
    clock_gettime(CLOCK_MONOTONIC, &start);
    atexit(report);
  }
  unsigned until_poll = TICKS_PER_POLL;
  for (unsigned until_tick = STEPS_PER_TICK; steps < limit; ++steps) {
    while (interrupts_changed)
      take_interrupt(&state);
    step(&state);
#ifdef ISAKIT_STATE_mcycle
    if (counts_cycle)
      ++state.mcycle;
#endif
    if (--until_tick == 0) {
      until_tick = STEPS_PER_TICK;
      ++state.mtime;
      interrupts_changed = 1;
      if (--until_poll == 0) {
        until_poll = TICKS_PER_POLL;
        console_poll();
      }
    }
  }
  fatal("the limit of steps was reached");
}
