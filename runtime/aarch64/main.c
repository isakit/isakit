//===- main.c - User mode of the C runtime --------------------------------===//
//
// Loads a statically linked AArch64 Linux executable into the guest address
// space, builds its initial stack as the Linux ABI specifies, and runs it on
// the model one instruction at a time. An instruction that does not branch
// advances the PC, and a supervisor call runs the system call on the host.
//
//===----------------------------------------------------------------------===//

#include "aarch64.h"

#include <elf.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if !defined(ISAKIT_STATE_PC) || !defined(ISAKIT_STATE_R) ||                   \
    !defined(ISAKIT_STATE_SP_EL0)
#error "user mode requires a model that holds PC, R, and SP_EL0"
#endif

#if !defined(ISAKIT_CUT_Hint_Branch) ||                                        \
    !defined(ISAKIT_CUT_AArch64_TakeException)
#error "user mode requires the cuts Hint_Branch and AArch64_TakeException"
#endif

// The load address of a position-independent executable.
#define GUEST_PIE_BASE UINT64_C(0x10000000)

// The hardware capabilities of the linux-user configuration, in the bits of
// the uapi header asm/hwcap.h of Linux. AT_HWCAP has FP, ASIMD, AES, PMULL,
// SHA1, SHA2, CRC32, ATOMICS, ASIMDRDM, JSCVT, LRCPC, DCPOP, SHA3, SM3, SM4,
// ASIMDDP, SHA512, ILRCPC, FLAGM, and SB, and AT_HWCAP2 has DCPODP, FLAGM2,
// FRINT, I8MM, and RNG.
#define GUEST_HWCAP UINT64_C(0x2c3fb1fb)
#define GUEST_HWCAP2 UINT64_C(0x12181)

// A direct-mapped cache of the roots of instructions, so that an instruction
// is decoded once.
static struct {
  uint32_t instr;
  isakit_root_fn root;
} decoded[1 << 16];

const struct guest_abi guest_abi = {
    .machine = "aarch64",
    .number_register = 8,
    .argument_registers = {0, 1, 2, 3, 4, 5},
    .result_register = 0,
    .o_directory = 040000,
    .o_nofollow = 0100000,
    .o_direct = 0200000,
    .o_largefile = 0400000,
    .sigaction_size = 32,
    .flush_icache = UINT64_MAX,
};

struct isakit_state *guest_state;
FILE *runtime_log;
const char *guest_path;
static uint64_t steps;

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

uint64_t guest_pc(void) { return guest_state->PC; }

uint64_t guest_register(unsigned n) {
  return n < 31 ? (uint64_t)guest_state->R.e[n] : 0;
}

void guest_set_register(unsigned n, uint64_t value) {
  if (n < 31)
    guest_state->R.e[n] = value;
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

  Elf64_Ehdr *eh = (Elf64_Ehdr *)file;
  if (size < sizeof *eh || memcmp(eh->e_ident, ELFMAG, SELFMAG) ||
      eh->e_ident[EI_CLASS] != ELFCLASS64 || eh->e_machine != EM_AARCH64)
    fatal("%s is not an AArch64 ELF executable", path);
  if (eh->e_phoff > size ||
      (uint64_t)eh->e_phnum * sizeof(Elf64_Phdr) > size - eh->e_phoff)
    fatal("%s has program headers outside the file", path);
  if (eh->e_type != ET_EXEC && eh->e_type != ET_DYN)
    fatal("%s is not an executable", path);
  uint64_t base = eh->e_type == ET_DYN ? GUEST_PIE_BASE : 0;

  struct image image = {base + eh->e_entry, 0, eh->e_phnum, 0};
  Elf64_Phdr *ph = (Elf64_Phdr *)(file + eh->e_phoff);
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
  uint64_t platform = push(&sp, "aarch64", 8);
  uint8_t random_bytes[16];
  for (int i = 0; i < 16; ++i)
    random_bytes[i] = (uint8_t)rand();
  uint64_t random_address = push(&sp, random_bytes, 16);
  sp &= ~UINT64_C(15);

  uint64_t auxv[][2] = {
      {AT_PHDR, image->phdr},
      {AT_PHENT, sizeof(Elf64_Phdr)},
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
      {AT_HWCAP2, GUEST_HWCAP2},
      {AT_CLKTCK, 100},
      {AT_SECURE, 0},
      {AT_RANDOM, random_address},
      {AT_EXECFN, args[0]},
      {AT_PLATFORM, platform},
      {AT_NULL, 0},
  };
  uint64_t words = 1 + (uint64_t)argc + 1 + (uint64_t)envc + 1 +
                   sizeof auxv / sizeof(uint64_t);
  sp -= words * 8;
  sp &= ~UINT64_C(15);
  uint64_t *stack = guest_pointer(sp, words * 8);
  uint64_t k = 0;
  stack[k++] = (uint64_t)argc;
  for (int i = 0; i < argc; ++i)
    stack[k++] = args[i];
  stack[k++] = 0;
  for (int i = 0; i < envc; ++i)
    stack[k++] = envs[i];
  stack[k++] = 0;
  memcpy(stack + k, auxv, sizeof auxv);
  free(args);
  free(envs);
  return sp;
}

// Sets the System registers that Linux configures for EL0.
static void reset(struct isakit_state *s) {
#ifdef ISAKIT_STATE_SCTLR_EL1
  // RES1 bits, M, C, SA, SA0, I, DZE, UCT, nTWI, nTWE, and UCI.
  s->SCTLR_EL1 = UINT64_C(0x30d00800) | UINT64_C(0x405d01d);
#endif
#ifdef ISAKIT_STATE_MPIDR_EL1
  s->MPIDR_EL1 = UINT64_C(0x80000000);
#endif
#ifdef ISAKIT_STATE_TCR_EL1
  // TBI0, so that the top byte of an address at EL0 is ignored.
  s->TCR_EL1 = UINT64_C(1) << 37;
#endif
  (void)s;
}

// Counts an instruction and reports the speed periodically.
static void count(const struct timespec *start) {
  if ((++steps & ((UINT64_C(1) << 26) - 1)) != 0)
    return;
  struct timespec now;
  clock_gettime(CLOCK_MONOTONIC, &now);
  double elapsed = (double)(now.tv_sec - start->tv_sec) +
                   (double)(now.tv_nsec - start->tv_nsec) * 1e-9;
  fprintf(runtime_log, "isakit-user: %llu instructions, %.2f MIPS\n",
          (unsigned long long)steps, (double)steps / elapsed * 1e-6);
}

static const char *exception_name(unsigned type) {
  switch (type) {
  case ISAKIT_Exception_Uncategorized:
    return "undefined instruction";
  case ISAKIT_Exception_SPAlignment:
    return "stack pointer alignment fault";
  case ISAKIT_Exception_PCAlignment:
    return "PC alignment fault";
  case ISAKIT_Exception_DataAbort:
    return "data abort";
  case ISAKIT_Exception_SoftwareBreakpoint:
    return "breakpoint";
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
  s->SP_EL0 = build_stack(&image, argc - 1, argv + 1, environ);
  s->PC = image.entry;
  reset(s);

  int stats = getenv("ISAKIT_STATS") != NULL;
  struct timespec start;
  clock_gettime(CLOCK_MONOTONIC, &start);
  for (;;) {
    uint64_t pc = s->PC;
    if (pc & 3)
      fatal("PC alignment fault at PC 0x%llx", (unsigned long long)pc);
    uint32_t instr;
    memcpy(&instr, guest_pointer(pc, 4), 4);
    branch_taken = 0;
    unsigned slot = (instr * UINT32_C(2654435761)) >> 16;
    if (!decoded[slot].root || decoded[slot].instr != instr) {
      decoded[slot].instr = instr;
      decoded[slot].root = isakit_decode(instr);
    }
    isakit_outcome outcome = decoded[slot].root ? decoded[slot].root(s, instr)
                                                : ISAKIT_OUTCOME_Undecoded;
    if (stats)
      count(&start);
    // Most instructions retire without branching.
    if (outcome == ISAKIT_OUTCOME_Retired && !undefined_system) {
      if (!branch_taken)
        s->PC = pc + 4;
      continue;
    }
#ifdef ISAKIT_OUTCOME_Exception_EndOfInstructionException
    // An instruction that executes as a NOP ends early as retired.
    if (outcome == ISAKIT_OUTCOME_Exception_EndOfInstructionException &&
        s->payload.EndOfInstructionException.reason ==
            ISAKIT_EndOfInstructionReason_Retired)
      outcome = ISAKIT_OUTCOME_Retired;
#endif
    if (outcome == ISAKIT_OUTCOME_Retired) {
      if (undefined_system)
        fatal("unsupported System register or instruction 0x%08x at PC "
              "0x%llx",
              instr, (unsigned long long)pc);
      if (!branch_taken)
        s->PC = pc + 4;
      continue;
    }
    if (outcome == ISAKIT_OUTCOME_Cut_AArch64_TakeException) {
      if (last_exception.type == ISAKIT_Exception_SupervisorCall) {
        syscall_run(s);
        s->PC = pc + 4;
        continue;
      }
      fatal("%s (exception %u, ISS 0x%llx, address 0x%llx) at PC 0x%llx, "
            "instruction 0x%08x",
            exception_name(last_exception.type), last_exception.type,
            (unsigned long long)last_exception.iss,
            (unsigned long long)last_exception.vaddress, (unsigned long long)pc,
            instr);
    }
    fatal("outcome %s at PC 0x%llx, instruction 0x%08x",
          isakit_outcome_names[outcome], (unsigned long long)pc, instr);
  }
}
