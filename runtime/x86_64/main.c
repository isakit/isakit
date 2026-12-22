//===- main.c - x86-64 user mode of the C runtime -------------------------===//
//
// Loads a statically linked x86-64 Linux executable into the guest address
// space, builds its initial stack as the Linux ABI specifies, and runs it on
// the model one instruction at a time. A root reads its instruction from a
// window of 15 bytes at RIP and leaves RIP at the next instruction. SYSCALL
// runs the system call on the host after the root returns, and an exception
// or a software interrupt ends the program.
//
//===----------------------------------------------------------------------===//

#include "x86_64.h"

#include "decode.h"

#include <elf.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#if !defined(ISAKIT_STATE_RIP) || !defined(ISAKIT_STATE_GPR) ||                \
    !defined(ISAKIT_STATE_RFLAGS)
#error "user mode requires a model that holds RIP, GPR, and RFLAGS"
#endif

#if !defined(ISAKIT_CUT_Instr_SYSCALL) ||                                      \
    !defined(ISAKIT_OUTCOME_Exception_X86__Event)
#error "user mode requires the cut Instr_SYSCALL and the outcome of X86::Event"
#endif

// The load address of a position-independent executable.
#define GUEST_PIE_BASE UINT64_C(0x10000000)

// The registers in the order of their numbers in an instruction.
enum { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11 };

const struct guest_abi guest_abi = {
    .machine = "x86_64",
    .number_register = RAX,
    .argument_registers = {RDI, RSI, RDX, R10, R8, R9},
    .result_register = RAX,
    .o_directory = 0200000,
    .o_nofollow = 0400000,
    .o_direct = 040000,
    .o_largefile = 0100000,
    .sigaction_size = 32,
    .flush_icache = UINT64_MAX,
    .translate_syscall = x86_64_syscall,
};

struct isakit_state *guest_state;
FILE *runtime_log;
const char *guest_path;
bool syscall_pending;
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

uint64_t guest_pc(void) { return guest_state->RIP; }

uint64_t guest_register(unsigned n) {
  return n < 16 ? (uint64_t)guest_state->GPR.e[n] : 0;
}

void guest_set_register(unsigned n, uint64_t value) {
  if (n < 16)
    guest_state->GPR.e[n] = value;
}

uint64_t guest_load(uint64_t address, unsigned size) {
  const uint8_t *p = guest_pointer(address, size);
  uint64_t value = 0;
  for (unsigned i = size; i-- > 0;)
    value = value << 8 | p[i];
  return value;
}

void guest_store(uint64_t address, uint64_t value, unsigned size) {
  uint8_t *p = guest_pointer(address, size);
  for (unsigned i = 0; i < size; ++i)
    p[i] = (uint8_t)(value >> (8 * i));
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
      eh->e_ident[EI_CLASS] != ELFCLASS64 ||
      eh->e_ident[EI_DATA] != ELFDATA2LSB || eh->e_machine != EM_X86_64)
    fatal("%s is not an x86-64 ELF executable", path);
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
    if (ph[i].p_offset > size || ph[i].p_filesz > size - ph[i].p_offset ||
        ph[i].p_filesz > ph[i].p_memsz || !guest_valid(address, ph[i].p_memsz))
      fatal("%s has a malformed segment", path);
    // The window of an instruction at the end of an executable segment
    // extends past it.
    uint64_t mapped = ph[i].p_memsz + (ph[i].p_flags & PF_X ? 15 : 0);
    guest_map(address, mapped);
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
  uint64_t platform = push(&sp, "x86_64", 7);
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
      {AT_HWCAP, GUEST_CPUID_1_EDX},
      {AT_HWCAP2, 0},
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
  uint64_t k = 0;
  guest_store(sp + 8 * k++, (uint64_t)argc, 8);
  for (int i = 0; i < argc; ++i)
    guest_store(sp + 8 * k++, args[i], 8);
  guest_store(sp + 8 * k++, 0, 8);
  for (int i = 0; i < envc; ++i)
    guest_store(sp + 8 * k++, envs[i], 8);
  guest_store(sp + 8 * k++, 0, 8);
  for (size_t i = 0; i < sizeof auxv / sizeof auxv[0]; ++i) {
    guest_store(sp + 8 * k++, auxv[i][0], 8);
    guest_store(sp + 8 * k++, auxv[i][1], 8);
  }
  free(args);
  free(envs);
  return sp;
}

// A flat data segment of DPL 3 with a base of zero, as Linux leaves FS and
// GS.
#define FLAT_DATA_SEGMENT UINT64_C(0x00cff3000000ffff)

// Sets the state that Linux gives a new program: the x87 FPU and MXCSR after
// FNINIT and LDMXCSR of their defaults, the interrupt flag, and flat FS and
// GS segments.
static void reset(struct isakit_state *s) {
  s->RFLAGS = 0x202;
#ifdef ISAKIT_STATE_MXCSR
  s->MXCSR = 0x1f80;
#endif
#ifdef ISAKIT_STATE_FP87_Control
  s->FP87_Control = 0x37f;
#endif
#ifdef ISAKIT_STATE_FP87_Tag_Word
  s->FP87_Tag_Word = 0xffff;
#endif
#ifdef ISAKIT_STATE_FS_descriptor
  s->FS.descriptor = FLAT_DATA_SEGMENT;
#endif
#ifdef ISAKIT_STATE_FS_descriptor_valid
  s->FS.descriptor_valid = 1;
#endif
#ifdef ISAKIT_STATE_FS_is_64bit_mode_data_segment
  s->FS.is_64bit_mode_data_segment = 1;
#endif
#ifdef ISAKIT_STATE_GS_descriptor
  s->GS.descriptor = FLAT_DATA_SEGMENT;
#endif
#ifdef ISAKIT_STATE_GS_descriptor_valid
  s->GS.descriptor_valid = 1;
#endif
#ifdef ISAKIT_STATE_GS_is_64bit_mode_data_segment
  s->GS.is_64bit_mode_data_segment = 1;
#endif
  (void)s;
}

// The base of a segment descriptor, which bits 63:56, 39:32, and 31:16 hold,
// with the upper half of a base in 64-bit mode.
static uint64_t segment_base(uint64_t descriptor, uint64_t high) {
  return (descriptor >> 16 & 0xffffff) | (descriptor >> 56 & 0xff) << 24 |
         (high & 0xffffffff) << 32;
}

static uint64_t with_base(uint64_t descriptor, uint64_t base) {
  descriptor &= ~(UINT64_C(0xff) << 56 | UINT64_C(0xffffff) << 16);
  return descriptor | (base & 0xffffff) << 16 | (base >> 24 & 0xff) << 56;
}

uint64_t guest_fs_base(void) {
#if defined(ISAKIT_STATE_FS_descriptor) &&                                     \
    defined(ISAKIT_STATE_FS_descriptor_high)
  return segment_base(guest_state->FS.descriptor,
                      guest_state->FS.descriptor_high);
#else
  return 0;
#endif
}

void guest_set_fs_base(uint64_t base) {
#if defined(ISAKIT_STATE_FS_descriptor) &&                                     \
    defined(ISAKIT_STATE_FS_descriptor_high)
  guest_state->FS.descriptor = with_base(guest_state->FS.descriptor, base);
  guest_state->FS.descriptor_high = base >> 32;
#else
  (void)base;
#endif
}

uint64_t guest_gs_base(void) {
#if defined(ISAKIT_STATE_GS_descriptor) &&                                     \
    defined(ISAKIT_STATE_GS_descriptor_high)
  return segment_base(guest_state->GS.descriptor,
                      guest_state->GS.descriptor_high);
#else
  return 0;
#endif
}

void guest_set_gs_base(uint64_t base) {
#if defined(ISAKIT_STATE_GS_descriptor) &&                                     \
    defined(ISAKIT_STATE_GS_descriptor_high)
  guest_state->GS.descriptor = with_base(guest_state->GS.descriptor, base);
  guest_state->GS.descriptor_high = base >> 32;
#else
  (void)base;
#endif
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

static const char *exception_name(unsigned vector) {
  switch (vector) {
  case 0:
    return "divide error";
  case 1:
    return "debug exception";
  case 3:
    return "breakpoint";
  case 4:
    return "overflow";
  case 5:
    return "bound range exceeded";
  case 6:
    return "invalid opcode";
  case 7:
    return "device not available";
  case 13:
    return "general protection fault";
  case 14:
    return "page fault";
  case 16:
    return "x87 floating-point error";
  case 17:
    return "alignment check";
  case 19:
    return "SIMD floating-point exception";
  default:
    return "exception";
  }
}

// The bytes of the instruction window, which is a little-endian load of 15
// bytes.
static void print_window(isakit_b120 window, char *out) {
  for (int i = 0; i < 15; ++i)
    sprintf(out + 3 * i, "%02x ", (unsigned)(uint8_t)(window >> (8 * i)));
  out[44] = 0;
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
  s->GPR.e[RSP] = build_stack(&image, argc - 1, argv + 1, environ);
  s->RIP = image.entry;
  reset(s);

  int stats = getenv("ISAKIT_STATS") != NULL;
  struct timespec start;
  clock_gettime(CLOCK_MONOTONIC, &start);
  for (;;) {
    uint64_t rip = s->RIP;
    const uint8_t *bytes = guest_pointer(rip, 15);
    const struct decoded *instr = decode(bytes);
    syscall_pending = false;
    isakit_outcome outcome = ISAKIT_OUTCOME_Undecoded;
    unsigned skip = instr->skip;
#ifdef ISAKIT_STATE_Repeat_String_Operation
    // The iterations of a string instruction end when it has overwritten
    // itself.
    static isakit_root_fn repeated;
    if (s->Repeat_String_Operation && instr->root != repeated)
      s->Repeat_String_Operation = 0;
#endif
    if (instr->root) {
      s->RIP = rip + skip;
      outcome = instr->root(s, instr->canonical);
    }
    if (skip) {
#ifdef ISAKIT_STATE_Next_IP
      // An instruction with the prefixes that the decoder left out is longer
      // than the 15 bytes that the processor allows.
      if (outcome == ISAKIT_OUTCOME_Retired && s->Next_IP - rip > 15)
        fatal("general protection fault (instruction longer than 15 bytes) "
              "at RIP 0x%llx",
              (unsigned long long)rip);
#endif
    }
#ifdef ISAKIT_STATE_Repeat_String_Operation
    // The next iteration of a string instruction starts again at its prefixes.
    if (s->Repeat_String_Operation) {
      repeated = instr->root;
      s->RIP = rip;
    }
#endif
    if (stats)
      count(&start);
    if (outcome == ISAKIT_OUTCOME_Retired) {
      if (!syscall_pending)
        continue;
      // SYSCALL leaves the address of the next instruction in RCX and
      // RFLAGS in R11, as the kernel sees them.
      s->GPR.e[RCX] = s->RIP;
      s->GPR.e[R11] = s->RFLAGS;
      syscall_run(s);
      continue;
    }
    char text[48];
    print_window(instr->window, text);
    if (outcome == ISAKIT_OUTCOME_Exception_X86__Event) {
      unsigned vector = (unsigned)s->payload.X86__Event.vector;
      if (s->payload.X86__Event.event_type ==
          ISAKIT_Vectored_Event_Type_Hardware_Exception)
        fatal("%s (vector %u, error code 0x%x, address 0x%llx) at RIP 0x%llx, "
              "bytes %s",
              exception_name(vector), vector,
              (unsigned)s->payload.X86__Event.error_code,
              (unsigned long long)s->payload.X86__Event.linear_address,
              (unsigned long long)rip, text);
      fatal("software interrupt %u at RIP 0x%llx, bytes %s", vector,
            (unsigned long long)rip, text);
    }
    if (outcome == ISAKIT_OUTCOME_Undecoded)
      fatal("undefined instruction at RIP 0x%llx, bytes %s",
            (unsigned long long)rip, text);
    fatal("outcome %s at RIP 0x%llx, bytes %s", isakit_outcome_names[outcome],
          (unsigned long long)rip, text);
  }
}
