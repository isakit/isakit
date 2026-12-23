//===- syscall32.c - RV32 system calls of the user-mode runtime -----------===//
//
// Translates the system calls of RV32 to the generic ones of Linux that the
// common part serves. RV32 passes a 64-bit argument in two registers, the low
// half first, has system calls of its own for 64-bit times in place of the
// generic ones, and gives the offset of a mapping in pages.
//
//===----------------------------------------------------------------------===//

#include "riscv.h"

#if ISAKIT_STATE_PC == 32

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/sysinfo.h>
#include <unistd.h>

enum {
  SYS_fcntl64 = 25,
  SYS_truncate64 = 45,
  SYS_ftruncate64 = 46,
  SYS_llseek = 62,
  SYS_read = 63,
  SYS_write = 64,
  SYS_pread64 = 67,
  SYS_pwrite64 = 68,
  SYS_newfstatat = 79,
  SYS_fstat = 80,
  SYS_utimensat = 88,
  SYS_futex = 98,
  SYS_nanosleep = 101,
  SYS_clock_gettime = 113,
  SYS_clock_getres = 114,
  SYS_clock_nanosleep = 115,
  SYS_getrlimit = 163,
  SYS_gettimeofday = 169,
  SYS_sysinfo = 179,
  SYS_mmap2 = 222,
  SYS_clock_gettime64 = 403,
  SYS_clock_getres_time64 = 406,
  SYS_clock_nanosleep_time64 = 407,
  SYS_utimensat_time64 = 412,
  SYS_futex_time64 = 422,
};

// The commands of fcntl for locks with 64-bit offsets, which follow those with
// 32-bit ones, and their distance from the commands of RV64.
#define F_GETLK_32 5
#define F_SETLKW_32 7
#define F_GETLK_64 12
#define F_SETLKW_64 14
#define LOCK_COMMANDS (F_GETLK_64 - F_GETLK_32)

static uint64_t pair(const uint64_t *args) { return args[0] | args[1] << 32; }

// Runs a command of fcntl for a lock with 32-bit offsets.
static int64_t lock(const uint64_t *args) {
  struct {
    int16_t type, whence;
    int32_t start, length, process;
  } *guest = guest_pointer(args[2], sizeof *guest);
  struct flock host = {.l_type = guest->type,
                       .l_whence = guest->whence,
                       .l_start = guest->start,
                       .l_len = guest->length,
                       .l_pid = guest->process};
  if (fcntl((int)args[0], (int)args[1], &host) < 0)
    return -errno;
  if (args[1] != F_GETLK_32)
    return 0;
  if (host.l_type != F_UNLCK &&
      (host.l_start > INT32_MAX || host.l_len > INT32_MAX))
    return -EOVERFLOW;
  guest->type = host.l_type;
  guest->whence = host.l_whence;
  guest->start = (int32_t)host.l_start;
  guest->length = (int32_t)host.l_len;
  guest->process = host.l_pid;
  return 0;
}

static int64_t seek(const uint64_t *args) {
  off_t offset =
      lseek((int)args[0], (off_t)(args[1] << 32 | args[2]), (int)args[4]);
  if (offset < 0)
    return -errno;
  memcpy(guest_pointer(args[3], sizeof offset), &offset, sizeof offset);
  return 0;
}

static int64_t put_sysinfo(uint64_t address) {
  struct sysinfo host;
  if (sysinfo(&host) < 0)
    return -errno;
  struct {
    int32_t uptime;
    uint32_t loads[3], totalram, freeram, sharedram, bufferram, totalswap;
    uint32_t freeswap;
    uint16_t procs, pad;
    uint32_t totalhigh, freehigh, mem_unit;
    uint8_t unused[8];
  } out = {
      .uptime = (int32_t)host.uptime,
      .procs = host.procs,
      .mem_unit = GUEST_PAGE,
  };
  // The unit of a page lets the sizes fit.
#define PAGES(field)                                                           \
  out.field = (uint32_t)(host.field * host.mem_unit / GUEST_PAGE)
  PAGES(totalram), PAGES(freeram), PAGES(sharedram), PAGES(bufferram);
  PAGES(totalswap), PAGES(freeswap), PAGES(totalhigh), PAGES(freehigh);
#undef PAGES
  for (unsigned i = 0; i < 3; ++i)
    out.loads[i] = (uint32_t)host.loads[i];
  memcpy(guest_pointer(address, sizeof out), &out, sizeof out);
  return 0;
}

int rv32_translate_syscall(uint64_t *number, uint64_t *args, int64_t *result) {
  switch (*number) {
  case SYS_fcntl64:
    if (args[1] >= F_GETLK_32 && args[1] <= F_SETLKW_32) {
      *result = lock(args);
      return 1;
    }
    if (args[1] >= F_GETLK_64 && args[1] <= F_SETLKW_64)
      args[1] -= LOCK_COMMANDS;
    return 0;
  case SYS_truncate64:
  case SYS_ftruncate64:
    args[1] = pair(args + 1);
    return 0;
  case SYS_llseek:
    *result = seek(args);
    return 1;
  case SYS_pread64:
  case SYS_pwrite64:
    args[3] = pair(args + 3);
    [[fallthrough]];
  case SYS_read:
  case SYS_write:
    // A count is negative as a word from 2 GiB on.
    if (args[2] <= INT32_MAX)
      return 0;
    *result = -EINVAL;
    return 1;
  case SYS_sysinfo:
    *result = put_sysinfo(args[0]);
    return 1;
  case SYS_mmap2:
    args[4] = (uint64_t)(int32_t)args[4];
    args[5] *= GUEST_PAGE;
    return 0;
  case SYS_clock_gettime64:
    *number = SYS_clock_gettime;
    return 0;
  case SYS_clock_getres_time64:
    *number = SYS_clock_getres;
    return 0;
  case SYS_clock_nanosleep_time64:
    *number = SYS_clock_nanosleep;
    return 0;
  case SYS_utimensat_time64:
    *number = SYS_utimensat;
    return 0;
  case SYS_futex_time64:
    *number = SYS_futex;
    return 0;
  // The generic system calls that RV32 does not have.
  case SYS_newfstatat:
  case SYS_fstat:
  case SYS_utimensat:
  case SYS_futex:
  case SYS_nanosleep:
  case SYS_clock_gettime:
  case SYS_clock_getres:
  case SYS_clock_nanosleep:
  case SYS_getrlimit:
  case SYS_gettimeofday:
    *result = -ENOSYS;
    return 1;
  default:
    return 0;
  }
}

#endif
