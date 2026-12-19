//===- syscall.c - x86-64 system calls of the user-mode runtime -----------===//
//
// Translates the x86-64 system call numbers to the generic ones of Linux that
// the common part serves. A system call without a generic counterpart, such
// as open or access, becomes the generic system call relative to the current
// directory, and the system calls of the stat family, whose structure has
// its own layout on x86-64, and arch_prctl, which sets the FS and GS bases,
// are served here.
//
//===----------------------------------------------------------------------===//

#include "x86_64.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

// The generic system call numbers that the x86-64 ones translate to.
enum {
  GENERIC_getcwd = 17,
  GENERIC_dup = 23,
  GENERIC_dup3 = 24,
  GENERIC_fcntl = 25,
  GENERIC_ioctl = 29,
  GENERIC_flock = 32,
  GENERIC_mkdirat = 34,
  GENERIC_unlinkat = 35,
  GENERIC_symlinkat = 36,
  GENERIC_linkat = 37,
  GENERIC_renameat = 38,
  GENERIC_truncate = 45,
  GENERIC_ftruncate = 46,
  GENERIC_faccessat = 48,
  GENERIC_chdir = 49,
  GENERIC_fchdir = 50,
  GENERIC_fchmod = 52,
  GENERIC_fchmodat = 53,
  GENERIC_openat = 56,
  GENERIC_close = 57,
  GENERIC_pipe2 = 59,
  GENERIC_getdents64 = 61,
  GENERIC_lseek = 62,
  GENERIC_read = 63,
  GENERIC_write = 64,
  GENERIC_readv = 65,
  GENERIC_writev = 66,
  GENERIC_pread64 = 67,
  GENERIC_pwrite64 = 68,
  GENERIC_readlinkat = 78,
  GENERIC_fsync = 82,
  GENERIC_fdatasync = 83,
  GENERIC_utimensat = 88,
  GENERIC_exit = 93,
  GENERIC_exit_group = 94,
  GENERIC_set_tid_address = 96,
  GENERIC_futex = 98,
  GENERIC_set_robust_list = 99,
  GENERIC_nanosleep = 101,
  GENERIC_clock_gettime = 113,
  GENERIC_clock_getres = 114,
  GENERIC_clock_nanosleep = 115,
  GENERIC_sched_getaffinity = 123,
  GENERIC_sched_yield = 124,
  GENERIC_kill = 129,
  GENERIC_tkill = 130,
  GENERIC_tgkill = 131,
  GENERIC_sigaltstack = 132,
  GENERIC_rt_sigaction = 134,
  GENERIC_rt_sigprocmask = 135,
  GENERIC_uname = 160,
  GENERIC_getrlimit = 163,
  GENERIC_umask = 166,
  GENERIC_prctl = 167,
  GENERIC_gettimeofday = 169,
  GENERIC_getpid = 172,
  GENERIC_getppid = 173,
  GENERIC_getuid = 174,
  GENERIC_geteuid = 175,
  GENERIC_getgid = 176,
  GENERIC_getegid = 177,
  GENERIC_gettid = 178,
  GENERIC_sysinfo = 179,
  GENERIC_brk = 214,
  GENERIC_munmap = 215,
  GENERIC_mremap = 216,
  GENERIC_clone = 220,
  GENERIC_mmap = 222,
  GENERIC_mprotect = 226,
  GENERIC_madvise = 233,
  GENERIC_prlimit64 = 261,
  GENERIC_renameat2 = 276,
  GENERIC_getrandom = 278,
  GENERIC_statx = 291,
  GENERIC_rseq = 293,
  GENERIC_clone3 = 435,
};

// The x86-64 system calls that are a generic one with the same arguments.
static const struct {
  uint16_t x86_64;
  uint16_t generic;
} same[] = {
    {0, GENERIC_read},
    {1, GENERIC_write},
    {3, GENERIC_close},
    {8, GENERIC_lseek},
    {9, GENERIC_mmap},
    {10, GENERIC_mprotect},
    {11, GENERIC_munmap},
    {12, GENERIC_brk},
    {13, GENERIC_rt_sigaction},
    {14, GENERIC_rt_sigprocmask},
    {16, GENERIC_ioctl},
    {17, GENERIC_pread64},
    {18, GENERIC_pwrite64},
    {19, GENERIC_readv},
    {20, GENERIC_writev},
    {24, GENERIC_sched_yield},
    {25, GENERIC_mremap},
    {28, GENERIC_madvise},
    {32, GENERIC_dup},
    {35, GENERIC_nanosleep},
    {39, GENERIC_getpid},
    {56, GENERIC_clone},
    {60, GENERIC_exit},
    {62, GENERIC_kill},
    {63, GENERIC_uname},
    {72, GENERIC_fcntl},
    {73, GENERIC_flock},
    {74, GENERIC_fsync},
    {75, GENERIC_fdatasync},
    {76, GENERIC_truncate},
    {77, GENERIC_ftruncate},
    {79, GENERIC_getcwd},
    {80, GENERIC_chdir},
    {81, GENERIC_fchdir},
    {91, GENERIC_fchmod},
    {95, GENERIC_umask},
    {96, GENERIC_gettimeofday},
    {97, GENERIC_getrlimit},
    {99, GENERIC_sysinfo},
    {102, GENERIC_getuid},
    {104, GENERIC_getgid},
    {107, GENERIC_geteuid},
    {108, GENERIC_getegid},
    {110, GENERIC_getppid},
    {131, GENERIC_sigaltstack},
    {157, GENERIC_prctl},
    {186, GENERIC_gettid},
    {200, GENERIC_tkill},
    {202, GENERIC_futex},
    {204, GENERIC_sched_getaffinity},
    {217, GENERIC_getdents64},
    {218, GENERIC_set_tid_address},
    {228, GENERIC_clock_gettime},
    {229, GENERIC_clock_getres},
    {230, GENERIC_clock_nanosleep},
    {231, GENERIC_exit_group},
    {234, GENERIC_tgkill},
    {257, GENERIC_openat},
    {258, GENERIC_mkdirat},
    {263, GENERIC_unlinkat},
    {264, GENERIC_renameat},
    {265, GENERIC_linkat},
    {266, GENERIC_symlinkat},
    {267, GENERIC_readlinkat},
    {268, GENERIC_fchmodat},
    {269, GENERIC_faccessat},
    {273, GENERIC_set_robust_list},
    {280, GENERIC_utimensat},
    {292, GENERIC_dup3},
    {293, GENERIC_pipe2},
    {302, GENERIC_prlimit64},
    {316, GENERIC_renameat2},
    {318, GENERIC_getrandom},
    {332, GENERIC_statx},
    {334, GENERIC_rseq},
    {435, GENERIC_clone3},
};

// The struct stat of x86-64.
struct x86_64_stat {
  uint64_t st_dev;
  uint64_t st_ino;
  uint64_t st_nlink;
  uint32_t st_mode;
  uint32_t st_uid;
  uint32_t st_gid;
  uint32_t pad0;
  uint64_t st_rdev;
  int64_t st_size;
  int64_t st_blksize;
  int64_t st_blocks;
  int64_t st_atime_sec;
  uint64_t st_atime_nsec;
  int64_t st_mtime_sec;
  uint64_t st_mtime_nsec;
  int64_t st_ctime_sec;
  uint64_t st_ctime_nsec;
  int64_t unused[3];
};

// Writes a struct stat to guest memory in the layout of x86-64, field by
// field in little-endian order.
static int64_t put_stat(int status, const struct stat *st, uint64_t address) {
  if (status < 0)
    return -errno;
  const struct {
    size_t offset;
    unsigned size;
    uint64_t value;
  } fields[] = {
      {offsetof(struct x86_64_stat, st_dev), 8, st->st_dev},
      {offsetof(struct x86_64_stat, st_ino), 8, st->st_ino},
      {offsetof(struct x86_64_stat, st_nlink), 8, st->st_nlink},
      {offsetof(struct x86_64_stat, st_mode), 4, st->st_mode},
      {offsetof(struct x86_64_stat, st_uid), 4, st->st_uid},
      {offsetof(struct x86_64_stat, st_gid), 4, st->st_gid},
      {offsetof(struct x86_64_stat, st_rdev), 8, st->st_rdev},
      {offsetof(struct x86_64_stat, st_size), 8, (uint64_t)st->st_size},
      {offsetof(struct x86_64_stat, st_blksize), 8, (uint64_t)st->st_blksize},
      {offsetof(struct x86_64_stat, st_blocks), 8, (uint64_t)st->st_blocks},
      {offsetof(struct x86_64_stat, st_atime_sec), 8,
       (uint64_t)st->st_atim.tv_sec},
      {offsetof(struct x86_64_stat, st_atime_nsec), 8,
       (uint64_t)st->st_atim.tv_nsec},
      {offsetof(struct x86_64_stat, st_mtime_sec), 8,
       (uint64_t)st->st_mtim.tv_sec},
      {offsetof(struct x86_64_stat, st_mtime_nsec), 8,
       (uint64_t)st->st_mtim.tv_nsec},
      {offsetof(struct x86_64_stat, st_ctime_sec), 8,
       (uint64_t)st->st_ctim.tv_sec},
      {offsetof(struct x86_64_stat, st_ctime_nsec), 8,
       (uint64_t)st->st_ctim.tv_nsec},
  };
  memset(guest_pointer(address, sizeof(struct x86_64_stat)), 0,
         sizeof(struct x86_64_stat));
  for (size_t i = 0; i < sizeof fields / sizeof fields[0]; ++i)
    guest_store(address + fields[i].offset, fields[i].value, fields[i].size);
  return 0;
}

static const char *string(uint64_t address) {
  return address ? (const char *)guest_pointer(address, 1) : NULL;
}

// The codes of arch_prctl.
enum {
  ARCH_SET_GS = 0x1001,
  ARCH_SET_FS = 0x1002,
  ARCH_GET_FS = 0x1003,
  ARCH_GET_GS = 0x1004,
};

static int64_t arch_prctl(uint64_t code, uint64_t address) {
  switch (code) {
  case ARCH_SET_FS:
    guest_set_fs_base(address);
    return 0;
  case ARCH_SET_GS:
    guest_set_gs_base(address);
    return 0;
  case ARCH_GET_FS:
    guest_store(address, guest_fs_base(), 8);
    return 0;
  case ARCH_GET_GS:
    guest_store(address, guest_gs_base(), 8);
    return 0;
  default:
    return -EINVAL;
  }
}

// Replaces a call with the generic system call of the given number, with the
// arguments that the caller has rewritten.
static int generic(uint64_t *number, uint64_t value) {
  *number = value;
  return 0;
}

int x86_64_syscall(uint64_t *number, uint64_t *args, int64_t *result) {
  const uint64_t cwd = (uint64_t)(int64_t)AT_FDCWD;
  uint64_t *a = args;
  struct stat st;
  switch (*number) {
  // stat, fstat, lstat, and newfstatat.
  case 4:
    *result = put_stat(stat(string(a[0]), &st), &st, a[1]);
    return 1;
  case 5:
    *result = put_stat(fstat((int)a[0], &st), &st, a[1]);
    return 1;
  case 6:
    *result = put_stat(lstat(string(a[0]), &st), &st, a[1]);
    return 1;
  case 262:
    *result =
        put_stat(fstatat((int)a[0], string(a[1]), &st, (int)a[3]), &st, a[2]);
    return 1;
  case 158:
    *result = arch_prctl(a[0], a[1]);
    return 1;
  // faccessat2, whose flags the generic faccessat leaves out.
  case 439:
    *result = faccessat((int)a[0], string(a[1]), (int)a[2], (int)a[3]) < 0
                  ? -errno
                  : 0;
    return 1;
  // time.
  case 201: {
    time_t now = time(NULL);
    if (a[0])
      guest_store(a[0], (uint64_t)now, 8);
    *result = now;
    return 1;
  }
  // dup2, which returns its second argument when the two are equal and the
  // first is open.
  case 33:
    if (a[0] == a[1]) {
      *result = fcntl((int)a[0], F_GETFD) < 0 ? -errno : (int64_t)a[1];
      return 1;
    }
    a[2] = 0;
    return generic(number, GENERIC_dup3);
  // open and creat.
  case 2:
  case 85: {
    uint64_t flags = *number == 85 ? O_CREAT | O_WRONLY | O_TRUNC : a[1];
    uint64_t mode = *number == 85 ? a[1] : a[2];
    a[3] = mode;
    a[2] = flags;
    a[1] = a[0];
    a[0] = cwd;
    return generic(number, GENERIC_openat);
  }
  // access, pipe, rename, mkdir, rmdir, link, unlink, symlink, readlink, and
  // chmod.
  case 21:
    a[2] = a[1];
    a[1] = a[0];
    a[0] = cwd;
    return generic(number, GENERIC_faccessat);
  case 22:
    a[1] = 0;
    return generic(number, GENERIC_pipe2);
  case 82:
  case 86:
    a[3] = a[1];
    a[2] = cwd;
    a[1] = a[0];
    a[0] = cwd;
    a[4] = 0;
    return generic(number, *number == 82 ? GENERIC_renameat : GENERIC_linkat);
  case 83:
    a[2] = a[1];
    a[1] = a[0];
    a[0] = cwd;
    return generic(number, GENERIC_mkdirat);
  case 84:
  case 87:
    a[2] = *number == 84 ? AT_REMOVEDIR : 0;
    a[1] = a[0];
    a[0] = cwd;
    return generic(number, GENERIC_unlinkat);
  case 88:
    a[2] = a[1];
    a[1] = cwd;
    return generic(number, GENERIC_symlinkat);
  case 89:
    a[3] = a[2];
    a[2] = a[1];
    a[1] = a[0];
    a[0] = cwd;
    return generic(number, GENERIC_readlinkat);
  case 90:
    a[2] = a[1];
    a[1] = a[0];
    a[0] = cwd;
    return generic(number, GENERIC_fchmodat);
  default:
    break;
  }
  for (size_t i = 0; i < sizeof same / sizeof same[0]; ++i)
    if (same[i].x86_64 == *number)
      return generic(number, same[i].generic);
  if (getenv("ISAKIT_STATS"))
    fprintf(runtime_log, "isakit-user: unsupported system call %llu\n",
            (unsigned long long)*number);
  *result = -ENOSYS;
  return 1;
}
