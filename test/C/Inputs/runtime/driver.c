// Runs system calls of the user-mode runtime on guest memory and prints what
// a program would observe.

#include "user.h"

#include <fcntl.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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

static struct isakit_state state;
static FILE *out;

_Noreturn void fatal(const char *format, ...) {
  va_list args;
  va_start(args, format);
  vfprintf(stderr, format, args);
  va_end(args);
  exit(127);
}

uint64_t guest_pc(void) { return state.PC; }

uint64_t guest_register(unsigned n) { return n < 31 ? state.R.e[n] : 0; }

void guest_set_register(unsigned n, uint64_t value) {
  if (n < 31)
    state.R.e[n] = value;
}

static int64_t sys(uint64_t number, uint64_t a0, uint64_t a1, uint64_t a2,
                   uint64_t a3, uint64_t a4, uint64_t a5) {
  uint64_t args[6] = {a0, a1, a2, a3, a4, a5};
  for (unsigned i = 0; i < 6; ++i)
    state.R.e[i] = args[i];
  state.R.e[8] = number;
  syscall_run(&state);
  return (int64_t)state.R.e[0];
}

static int64_t map(uint64_t address, uint64_t size, uint64_t flags) {
  return sys(222, address, size, 3, flags | 0x22, (uint64_t)-1, 0);
}

static int zero(uint64_t address, uint64_t size) {
  uint8_t *p = guest_pointer(address, size);
  for (uint64_t i = 0; i < size; ++i)
    if (p[i])
      return 0;
  return 1;
}

int main(int argc, char **argv) {
  out = fdopen(dup(1), "w");
  runtime_log = stderr;
  guest_path = argv[0];
  guest_state = &state;
  memory_init();
  guest_set_brk(0x400000);

  // A lower break releases its pages.
  int64_t brk = sys(214, 0, 0, 0, 0, 0, 0);
  sys(214, brk + 3 * 4096, 0, 0, 0, 0, 0);
  memset(guest_pointer(brk, 3 * 4096), 0x55, 3 * 4096);
  sys(214, brk, 0, 0, 0, 0, 0);
  sys(214, brk + 3 * 4096, 0, 0, 0, 0, 0);
  fprintf(out, "brk zero %d\n", zero(brk, 3 * 4096));

  // An unmapped range is mapped again as zero.
  int64_t a = map(0, 1 << 20, 0);
  memset(guest_pointer(a, 1 << 20), 0x55, 1 << 20);
  fprintf(out, "munmap %lld\n", (long long)sys(215, a, 1 << 20, 0, 0, 0, 0));
  int64_t b = map(0, 1 << 20, 0);
  fprintf(out, "remap zero %d\n", zero(b, 1 << 20));

  // MADV_DONTNEED clears private anonymous pages.
  memset(guest_pointer(b, 4096), 0x55, 4096);
  sys(233, b, 4096, 4, 0, 0, 0);
  fprintf(out, "madvise zero %d\n", zero(b, 4096));

  // A fixed mapping below the mmap area is not handed out again.
  uint64_t fixed = (GUEST_MMAP_TOP - (UINT64_C(256) << 20)) & ~UINT64_C(4095);
  fprintf(out, "fixed %d\n", map(fixed, 4096, 0x10) == (int64_t)fixed);
  int64_t big = map(0, UINT64_C(512) << 20, 0);
  fprintf(out, "overlap %d\n",
          big >= 0 && (uint64_t)big <= fixed &&
              fixed < (uint64_t)big + (UINT64_C(512) << 20));

  // Invalid mappings fail with the errors of Linux.
  fprintf(out, "munmap0 %lld\n", (long long)sys(215, b, 0, 0, 0, 0, 0));
  fprintf(out, "huge %lld\n", (long long)map(0, UINT64_C(1) << 40, 0));
  fprintf(out, "badfd %lld\n",
          (long long)sys(222, 0, 4096, 1, 2, (uint64_t)-1, 0));

  // The old actions of signals are the defaults.
  uint8_t *old = guest_pointer(b, 32);
  memset(old, 0x25, 32);
  sys(134, 2, 0, b, 8, 0, 0);
  fprintf(out, "sigaction zero %d\n", zero(b, 32));

  // Closing standard output frees its descriptor.
  char *path = guest_pointer(b + 64, 4096);
  snprintf(path, 4096, "%s.out", argv[1]);
  sys(57, 1, 0, 0, 0, 0, 0);
  int64_t fd = sys(56, (uint64_t)-100, b + 64, 01101, 0644, 0, 0);
  fprintf(out, "reopen %lld\n", (long long)fd);

  // Locks take a structure in guest memory.
  struct flock *lock = guest_pointer(b + 8192, sizeof(struct flock));
  memset(lock, 0, sizeof *lock);
  lock->l_type = F_WRLCK;
  lock->l_whence = SEEK_SET;
  fprintf(out, "setlk %lld\n",
          (long long)sys(25, fd, F_SETLK, b + 8192, 0, 0, 0));
  // O_LARGEFILE of the host does not read as O_NOFOLLOW of AArch64.
  int64_t flags = sys(25, fd, F_GETFL, 0, 0, 0, 0);
  fprintf(out, "nofollow %d\n", (flags & 0100000) != 0);

  // Files rename through renameat.
  char *target = guest_pointer(b + 4096 + 64, 4096);
  snprintf(path, 4096, "%s.out", argv[1]);
  snprintf(target, 4096, "%s.renamed", argv[1]);
  fprintf(out, "rename %lld\n",
          (long long)sys(38, (uint64_t)-100, b + 64, (uint64_t)-100,
                         b + 4096 + 64, 0, 0));

  // Directories list through getdents64.
  snprintf(path, 4096, ".");
  int64_t dir = sys(56, (uint64_t)-100, b + 64, 040000, 0, 0, 0);
  fprintf(out, "getdents %d\n", sys(61, dir, b + 8192, 4096, 0, 0, 0) > 0);

  // /proc/self/exe names the program.
  snprintf(path, 4096, "/proc/self/exe");
  int64_t n = sys(78, (uint64_t)-100, b + 64, b + 8192, 4096, 0, 0);
  char real[4096];
  realpath(argv[0], real);
  fprintf(out, "exe %d\n",
          n == (int64_t)strlen(real) &&
              memcmp(guest_pointer(b + 8192, n), real, n) == 0);
  return 0;
}
