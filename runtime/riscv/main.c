//===- main.c - RISC-V user mode of the C runtime -------------------------===//
//
// Loads a statically linked RV64 or RV32 Linux executable into the guest
// address space, builds its initial stack as the Linux ABI specifies, and runs
// it on the model one instruction at a time, 16-bit compressed instructions and
// 32-bit ones. A retired instruction has written the PC, and an environment
// call from user mode runs the system call on the host and resumes after the
// instruction.
//
//===----------------------------------------------------------------------===//

#include "riscv.h"

#include <elf.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if !defined(ISAKIT_STATE_PC) || !defined(ISAKIT_STATE_x1) ||                  \
    !defined(ISAKIT_STATE_x2) || !defined(ISAKIT_STATE_x10) ||                 \
    !defined(ISAKIT_STATE_x17) || !defined(ISAKIT_STATE_x31)
#error "user mode requires a model that holds PC and the registers x1 to x31"
#endif

#ifndef ISAKIT_CUT_isakit_trap
#error "user mode requires the cut isakit_trap"
#endif

#ifndef EM_RISCV
#define EM_RISCV 243
#endif

// The load address of a position-independent executable.
#define GUEST_PIE_BASE UINT64_C(0x10000000)

// The hardware capabilities of the user configuration, one bit for each
// letter of an extension: A, C, I, and M, along with F and D for a model with
// the single- and double-precision instructions.
#define GUEST_HWCAP_BIT(letter) (UINT64_C(1) << ((letter) - 'a'))
#ifdef ISAKIT_CUT_riscv_f32Add
#define GUEST_HWCAP_F GUEST_HWCAP_BIT('f')
#else
#define GUEST_HWCAP_F 0
#endif
#ifdef ISAKIT_CUT_riscv_f64Add
#define GUEST_HWCAP_D GUEST_HWCAP_BIT('d')
#else
#define GUEST_HWCAP_D 0
#endif
#define GUEST_HWCAP                                                            \
  (GUEST_HWCAP_BIT('a') | GUEST_HWCAP_BIT('c') | GUEST_HWCAP_BIT('i') |        \
   GUEST_HWCAP_BIT('m') | GUEST_HWCAP_F | GUEST_HWCAP_D)

// The width of the registers, and the ELF structures of that width.
#define XLEN ISAKIT_STATE_PC
#if XLEN == 32
#define ELF(type) Elf32_##type
#define ELF_CLASS ELFCLASS32
#else
#define ELF(type) Elf64_##type
#define ELF_CLASS ELFCLASS64
#endif

// The exception code of an environment call from user mode.
#define CAUSE_USER_ECALL 8

const struct guest_abi guest_abi = {
#if XLEN == 32
    .machine = "riscv32",
    .translate_syscall = rv32_translate_syscall,
#else
    .machine = "riscv64",
#endif
    .number_register = 17,
    .argument_registers = {10, 11, 12, 13, 14, 15},
    .result_register = 10,
    .o_directory = 0200000,
    .o_nofollow = 0400000,
    .o_direct = 040000,
    .o_largefile = 0100000,
    // The handler and the flags, which are words, and the mask.
    .sigaction_size = 2 * sizeof(guest_word) + 8,
    .flush_icache = 259,
    .arch_syscall = riscv_syscall,
};

// A direct-mapped cache of the roots of instructions, so that an instruction
// is decoded once.
static struct {
  uint32_t instr;
  isakit_root_fn root;
} decoded[1 << 16];

struct isakit_state *guest_state;
FILE *runtime_log;
const char *guest_path;
static uint64_t steps, retired;

_Noreturn void fatal(const char *format, ...) {
  fflush(stdout);
  va_list args;
  va_start(args, format);
  FILE *log = runtime_log ? runtime_log : stderr;
  fprintf(log, "isakit-user: ");
  vfprintf(log, format, args);
  fprintf(log, "\n");
  fflush(log);
  va_end(args);
  exit(127);
}

// The registers x1 to x31 are separate fields of the state.
typedef typeof(((struct isakit_state *)0)->x1) reg;

static reg *register_field(unsigned n) {
  struct isakit_state *s = guest_state;
  reg *fields[32] = {
      NULL,    &s->x1,  &s->x2,  &s->x3,  &s->x4,  &s->x5,  &s->x6,  &s->x7,
      &s->x8,  &s->x9,  &s->x10, &s->x11, &s->x12, &s->x13, &s->x14, &s->x15,
      &s->x16, &s->x17, &s->x18, &s->x19, &s->x20, &s->x21, &s->x22, &s->x23,
      &s->x24, &s->x25, &s->x26, &s->x27, &s->x28, &s->x29, &s->x30, &s->x31,
  };
  return n < 32 ? fields[n] : NULL;
}

uint64_t guest_pc(void) { return guest_state->PC; }

uint64_t guest_register(unsigned n) {
  reg *field = register_field(n);
  return field ? (uint64_t)*field : 0;
}

void guest_set_register(unsigned n, uint64_t value) {
  reg *field = register_field(n);
  if (field)
    *field = (reg)value;
}

struct image {
  uint64_t entry;
  uint64_t phdr;
  uint64_t phnum;
  uint64_t end;
};

static struct image load_elf(const char *path) {
  int fd = open(path, O_RDONLY);
  if (fd < 0)
    fatal("cannot open %s", path);
  struct stat st;
  if (fstat(fd, &st) != 0)
    fatal("cannot read %s", path);
  uint64_t size = (uint64_t)st.st_size;
  uint8_t *file = malloc(size ? size : 1);
  if (!file || read(fd, file, size) != (ssize_t)size)
    fatal("cannot read %s", path);
  close(fd);

  ELF(Ehdr) *eh = (ELF(Ehdr) *)file;
  if (size < sizeof *eh || memcmp(eh->e_ident, ELFMAG, SELFMAG) ||
      eh->e_ident[EI_CLASS] != ELF_CLASS || eh->e_machine != EM_RISCV)
    fatal("%s is not an RV%d ELF executable", path, XLEN);
  if (eh->e_phoff > size ||
      (uint64_t)eh->e_phnum * sizeof(ELF(Phdr)) > size - eh->e_phoff)
    fatal("%s has program headers outside the file", path);
  if (eh->e_type != ET_EXEC && eh->e_type != ET_DYN)
    fatal("%s is not an executable", path);
  uint64_t base = eh->e_type == ET_DYN ? GUEST_PIE_BASE : 0;

  struct image image = {base + eh->e_entry, 0, eh->e_phnum, 0};
  ELF(Phdr) *ph = (ELF(Phdr) *)(file + eh->e_phoff);
  for (unsigned i = 0; i < eh->e_phnum; ++i) {
    if (ph[i].p_type == PT_INTERP)
      fatal("%s is dynamically linked, which user mode does not support", path);
    if (ph[i].p_type == PT_PHDR)
      image.phdr = base + ph[i].p_vaddr;
    if (ph[i].p_type != PT_LOAD)
      continue;
    uint64_t address = base + ph[i].p_vaddr;
    // A segment with no file contents, such as one of only .bss, may have
    // an offset beyond the end of the file, as Linux accepts.
    if ((ph[i].p_filesz &&
         (ph[i].p_offset > size || ph[i].p_filesz > size - ph[i].p_offset)) ||
        ph[i].p_filesz > ph[i].p_memsz || !guest_valid(address, ph[i].p_memsz))
      fatal("%s has a malformed segment", path);
    guest_map(address, ph[i].p_memsz);
    if (ph[i].p_filesz)
      memcpy(guest_pointer(address, ph[i].p_filesz), file + ph[i].p_offset,
             ph[i].p_filesz);
    if (!image.phdr && eh->e_phoff >= ph[i].p_offset &&
        eh->e_phoff - ph[i].p_offset < ph[i].p_filesz)
      image.phdr = address + (eh->e_phoff - ph[i].p_offset);
    if (address + ph[i].p_memsz > image.end)
      image.end = address + ph[i].p_memsz;
  }
  free(file);
  return image;
}

static uint64_t push(uint64_t *sp, const void *data, uint64_t size) {
  *sp -= size;
  memcpy(guest_pointer(*sp, size), data, size);
  return *sp;
}

// Builds the initial stack: the argument count, the arguments, the
// environment, and the auxiliary vector, followed by the strings they point
// to. Returns the stack pointer.
static uint64_t build_stack(const struct image *image, int argc, char **argv,
                            char **envp) {
  guest_map(GUEST_STACK_TOP - GUEST_STACK_SIZE, GUEST_STACK_SIZE);
  uint64_t sp = GUEST_STACK_TOP;
  int envc = 0;
  while (envp[envc])
    ++envc;
  uint64_t *args = calloc((size_t)argc + 1, sizeof *args);
  uint64_t *envs = calloc((size_t)envc + 1, sizeof *envs);
  for (int i = argc - 1; i >= 0; --i)
    args[i] = push(&sp, argv[i], strlen(argv[i]) + 1);
  for (int i = envc - 1; i >= 0; --i)
    envs[i] = push(&sp, envp[i], strlen(envp[i]) + 1);
  uint8_t random_bytes[16];
  for (int i = 0; i < 16; ++i)
    random_bytes[i] = (uint8_t)rand();
  uint64_t random_address = push(&sp, random_bytes, 16);
  sp &= ~UINT64_C(15);

  guest_word auxv[][2] = {
      {AT_PHDR, image->phdr},
      {AT_PHENT, sizeof(ELF(Phdr))},
      {AT_PHNUM, image->phnum},
      {AT_PAGESZ, GUEST_PAGE},
      {AT_BASE, 0},
      {AT_FLAGS, 0},
      {AT_ENTRY, image->entry},
      {AT_UID, (uint64_t)getuid()},
      {AT_EUID, (uint64_t)geteuid()},
      {AT_GID, (uint64_t)getgid()},
      {AT_EGID, (uint64_t)getegid()},
      {AT_HWCAP, GUEST_HWCAP},
      {AT_CLKTCK, 100},
      {AT_SECURE, 0},
      {AT_RANDOM, random_address},
      {AT_EXECFN, args[0]},
      {AT_NULL, 0},
  };
  uint64_t words = 1 + (uint64_t)argc + 1 + (uint64_t)envc + 1 +
                   sizeof auxv / sizeof(guest_word);
  sp -= words * sizeof(guest_word);
  sp &= ~UINT64_C(15);
  guest_word *stack = guest_pointer(sp, words * sizeof(guest_word));
  uint64_t k = 0;
  stack[k++] = (guest_word)argc;
  for (int i = 0; i < argc; ++i)
    stack[k++] = (guest_word)args[i];
  stack[k++] = 0;
  for (int i = 0; i < envc; ++i)
    stack[k++] = (guest_word)envs[i];
  stack[k++] = 0;
  memcpy(stack + k, auxv, sizeof auxv);
  free(args);
  free(envs);
  return sp;
}

// The time CSR counts at the timebase frequency from the start of the run.
static uint64_t guest_time(const struct timespec *start) {
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  uint64_t ns = (uint64_t)(now.tv_sec - start->tv_sec) * UINT64_C(1000000000) +
                (uint64_t)now.tv_nsec - (uint64_t)start->tv_nsec;
  return ns / (UINT64_C(1000000000) / GUEST_TIMEBASE);
}

// Reports the speed periodically, after an instruction that the count of
// steps does not include yet.
static void count(const struct timespec *start) {
  uint64_t done = steps + 1;
  if ((done & ((UINT64_C(1) << 26) - 1)) != 0)
    return;
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  double elapsed = (double)(now.tv_sec - start->tv_sec) +
                   (double)(now.tv_nsec - start->tv_nsec) * 1e-9;
  fprintf(runtime_log, "isakit-user: %llu instructions, %.2f MIPS\n",
          (unsigned long long)done, (double)done / elapsed * 1e-6);
}

static const char *cause_name(unsigned cause) {
  switch (cause) {
  case 0:
    return "instruction address misaligned";
  case 1:
    return "instruction access fault";
  case 2:
    return "illegal instruction";
  case 3:
    return "breakpoint";
  case 4:
    return "load address misaligned";
  case 5:
    return "load access fault";
  case 6:
    return "store address misaligned";
  case 7:
    return "store access fault";
  case 12:
    return "instruction page fault";
  case 13:
    return "load page fault";
  case 15:
    return "store page fault";
  default:
    return "exception";
  }
}

int main(int argc, char **argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: %s program [arguments...]\n", argv[0]);
    return 2;
  }
  // The program may close the standard error of the host, so the runtime
  // reports through a copy of it.
  int log = fcntl(2, F_DUPFD_CLOEXEC, 100);
  runtime_log = log >= 0 ? fdopen(log, "w") : stderr;
  guest_path = argv[1];
  static struct isakit_state state;
  struct isakit_state *s = &state;
  guest_state = s;
  memory_init();
  struct image image = load_elf(argv[1]);
  guest_set_brk(image.end);
  extern char **environ;
  s->x2 = build_stack(&image, argc - 1, argv + 1, environ);
  s->PC = image.entry;

  int stats = getenv("ISAKIT_STATS") != NULL;
  struct timespec start;
  clock_gettime(CLOCK_MONOTONIC, &start);
  for (;; ++steps) {
    uint64_t pc = s->PC;
    if (pc & 1)
      fatal("instruction address misaligned at PC 0x%llx",
            (unsigned long long)pc);
    // A compressed instruction is the low 16 bits of the word, and the rest
    // of a 32-bit instruction follows in the next 16 bits.
    uint16_t low;
    memcpy(&low, guest_pointer(pc, 2), 2);
    uint32_t instr = low;
    if ((low & 3) == 3) {
      uint16_t high;
      memcpy(&high, guest_pointer(pc + 2, 2), 2);
      instr |= (uint32_t)high << 16;
    }
#ifdef ISAKIT_STATE_mcycle
    s->mcycle = steps;
#endif
#ifdef ISAKIT_STATE_minstret
    s->minstret = retired;
#endif
#ifdef ISAKIT_STATE_mtime
    if ((steps & 1023) == 0)
      s->mtime = guest_time(&start);
#endif
    unsigned slot = (instr * UINT32_C(2654435761)) >> 16;
    if (!decoded[slot].root || decoded[slot].instr != instr) {
      decoded[slot].instr = instr;
      decoded[slot].root = isakit_decode(instr);
    }
    isakit_outcome outcome = decoded[slot].root ? decoded[slot].root(s, instr)
                                                : ISAKIT_OUTCOME_Undecoded;
    if (stats)
      count(&start);
    if (outcome == ISAKIT_OUTCOME_Retired) {
      ++retired;
      continue;
    }
    if (outcome == ISAKIT_OUTCOME_Cut_isakit_trap) {
      if (last_trap.cause == CAUSE_USER_ECALL) {
        syscall_run(s);
        reservation_clear();
        s->PC = pc + 4;
        continue;
      }
      fatal("%s (exception code %u, trap value 0x%llx) at PC 0x%llx, "
            "instruction 0x%08x",
            cause_name(last_trap.cause), last_trap.cause,
            (unsigned long long)last_trap.value, (unsigned long long)pc, instr);
    }
    if (outcome == ISAKIT_OUTCOME_Undecoded)
      fatal("instruction 0x%08x at PC 0x%llx, which the model does not "
            "decode",
            instr, (unsigned long long)pc);
    fatal("outcome %s at PC 0x%llx, instruction 0x%08x",
          isakit_outcome_names[outcome], (unsigned long long)pc, instr);
  }
}
