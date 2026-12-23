//===- syscall.c - Linux system calls of the user-mode runtime ------------===//
//
// Serves the Linux system calls of a single-threaded program on the host, with
// the generic system call numbers and structures of Linux, as AArch64 and
// RISC-V have. An architecture with other system calls translates them to
// the generic ones or serves them itself. Arguments and results that are
// pointers refer to guest memory, and the structures whose layout differs
// between the guest and the host are converted. Threads, signals, and new
// processes are not supported.
//
//===----------------------------------------------------------------------===//

#include "user.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/sysinfo.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

enum {
  SYS_getcwd = 17,
  SYS_dup = 23,
  SYS_dup3 = 24,
  SYS_fcntl = 25,
  SYS_ioctl = 29,
  SYS_flock = 32,
  SYS_mkdirat = 34,
  SYS_unlinkat = 35,
  SYS_symlinkat = 36,
  SYS_linkat = 37,
  SYS_renameat = 38,
  SYS_truncate = 45,
  SYS_ftruncate = 46,
  SYS_faccessat = 48,
  SYS_chdir = 49,
  SYS_fchdir = 50,
  SYS_fchmod = 52,
  SYS_fchmodat = 53,
  SYS_openat = 56,
  SYS_close = 57,
  SYS_pipe2 = 59,
  SYS_getdents64 = 61,
  SYS_lseek = 62,
  SYS_read = 63,
  SYS_write = 64,
  SYS_readv = 65,
  SYS_writev = 66,
  SYS_pread64 = 67,
  SYS_pwrite64 = 68,
  SYS_readlinkat = 78,
  SYS_newfstatat = 79,
  SYS_fstat = 80,
  SYS_fsync = 82,
  SYS_fdatasync = 83,
  SYS_utimensat = 88,
  SYS_exit = 93,
  SYS_exit_group = 94,
  SYS_set_tid_address = 96,
  SYS_futex = 98,
  SYS_set_robust_list = 99,
  SYS_nanosleep = 101,
  SYS_clock_gettime = 113,
  SYS_clock_getres = 114,
  SYS_clock_nanosleep = 115,
  SYS_sched_getaffinity = 123,
  SYS_sched_yield = 124,
  SYS_kill = 129,
  SYS_tkill = 130,
  SYS_tgkill = 131,
  SYS_sigaltstack = 132,
  SYS_rt_sigaction = 134,
  SYS_rt_sigprocmask = 135,
  SYS_uname = 160,
  SYS_getrlimit = 163,
  SYS_umask = 166,
  SYS_prctl = 167,
  SYS_gettimeofday = 169,
  SYS_getpid = 172,
  SYS_getppid = 173,
  SYS_getuid = 174,
  SYS_geteuid = 175,
  SYS_getgid = 176,
  SYS_getegid = 177,
  SYS_gettid = 178,
  SYS_sysinfo = 179,
  SYS_brk = 214,
  SYS_munmap = 215,
  SYS_mremap = 216,
  SYS_clone = 220,
  SYS_mmap = 222,
  SYS_mprotect = 226,
  SYS_madvise = 233,
  SYS_prlimit64 = 261,
  SYS_renameat2 = 276,
  SYS_getrandom = 278,
  SYS_statx = 291,
  SYS_rseq = 293,
  SYS_clone3 = 435,
};

// The bit of O_LARGEFILE that the host kernel reports in the flags of a file.
#if defined(__x86_64__)
#define HOST_O_LARGEFILE 0100000
#elif defined(__aarch64__)
#define HOST_O_LARGEFILE 0400000
#else
#define HOST_O_LARGEFILE 0
#endif

// The struct stat of the guest, which follows the generic layout of Linux.
struct guest_stat {
  uint64_t st_dev;
  uint64_t st_ino;
  uint32_t st_mode;
  uint32_t st_nlink;
  uint32_t st_uid;
  uint32_t st_gid;
  uint64_t st_rdev;
  uint64_t pad1;
  int64_t st_size;
  int32_t st_blksize;
  int32_t pad2;
  int64_t st_blocks;
  int64_t st_atime_sec;
  uint64_t st_atime_nsec;
  int64_t st_mtime_sec;
  uint64_t st_mtime_nsec;
  int64_t st_ctime_sec;
  uint64_t st_ctime_nsec;
  uint32_t unused[2];
};

static int64_t result(int64_t value) { return value < 0 ? -errno : value; }

static void *pointer(uint64_t address, uint64_t size) {
  return address ? guest_pointer(address, size) : NULL;
}

static const char *string(uint64_t address) {
  return address ? (const char *)guest_pointer(address, 1) : NULL;
}

static int open_flags(uint64_t flags) {
  const struct guest_abi *g = &guest_abi;
  int host = (int)(flags & ~(g->o_directory | g->o_nofollow | g->o_direct |
                             g->o_largefile));
  if (flags & g->o_directory)
    host |= O_DIRECTORY;
  if (flags & g->o_nofollow)
    host |= O_NOFOLLOW;
  if (flags & g->o_direct)
    host |= O_DIRECT;
  return host;
}

static uint64_t guest_flags(int host) {
  const struct guest_abi *g = &guest_abi;
  uint64_t flags = (uint64_t)host & ~(uint64_t)(O_DIRECTORY | O_NOFOLLOW |
                                                O_DIRECT | HOST_O_LARGEFILE);
  if (host & O_DIRECTORY)
    flags |= g->o_directory;
  if (host & O_NOFOLLOW)
    flags |= g->o_nofollow;
  if (host & O_DIRECT)
    flags |= g->o_direct;
  if (host & HOST_O_LARGEFILE)
    flags |= g->o_largefile;
  return flags;
}

static int64_t put_stat(int64_t status, const struct stat *st,
                        uint64_t address) {
  if (status < 0)
    return -errno;
  struct guest_stat out;
  memset(&out, 0, sizeof out);
  out.st_dev = st->st_dev;
  out.st_ino = st->st_ino;
  out.st_mode = st->st_mode;
  out.st_nlink = (uint32_t)st->st_nlink;
  out.st_uid = st->st_uid;
  out.st_gid = st->st_gid;
  out.st_rdev = st->st_rdev;
  out.st_size = st->st_size;
  out.st_blksize = (int32_t)st->st_blksize;
  out.st_blocks = st->st_blocks;
  out.st_atime_sec = st->st_atim.tv_sec;
  out.st_atime_nsec = (uint64_t)st->st_atim.tv_nsec;
  out.st_mtime_sec = st->st_mtim.tv_sec;
  out.st_mtime_nsec = (uint64_t)st->st_mtim.tv_nsec;
  out.st_ctime_sec = st->st_ctim.tv_sec;
  out.st_ctime_nsec = (uint64_t)st->st_ctim.tv_nsec;
  memcpy(guest_pointer(address, sizeof out), &out, sizeof out);
  return 0;
}

// Reads a time of the guest, whose nanoseconds have padding in the high half
// when a word has 32 bits. Returns null for a null address.
static const struct timespec *get_time(uint64_t address, struct timespec *out) {
  if (!address)
    return NULL;
  const int64_t *time = guest_pointer(address, 16);
  out->tv_sec = time[0];
  out->tv_nsec = sizeof(guest_word) == 4 ? (int32_t)time[1] : time[1];
  return out;
}

// Builds host I/O vectors from guest ones, or returns null when a length is
// negative as a word.
static struct iovec *vectors(uint64_t address, uint64_t count) {
  if (count > 1024)
    return NULL;
  guest_word *guest = guest_pointer(address, count * 2 * sizeof *guest);
  struct iovec *host = calloc(count ? count : 1, sizeof *host);
  for (uint64_t i = 0; i < count; ++i) {
    if (guest[2 * i + 1] >> (8 * sizeof *guest - 1)) {
      free(host);
      return NULL;
    }
    host[i].iov_len = guest[2 * i + 1];
    host[i].iov_base = pointer(guest[2 * i], host[i].iov_len);
  }
  return host;
}

static int64_t do_mmap(uint64_t address, uint64_t length, uint64_t prot,
                       uint64_t flags, int64_t fd, uint64_t offset) {
  (void)prot;
  bool file = !(flags & MAP_ANONYMOUS);
  if (length == 0 || (file && (offset & (GUEST_PAGE - 1))))
    return -EINVAL;
  if (file && fd < 0)
    return -EBADF;
  uint64_t at = address;
  if (flags & MAP_FIXED) {
    if (at & (GUEST_PAGE - 1))
      return -EINVAL;
    if (!guest_valid(at, length))
      return -ENOMEM;
    guest_map_fixed(at, length);
    guest_zero(at, length);
  } else {
    at = guest_mmap_anywhere(length);
    if (!at)
      return -ENOMEM;
  }
  if (file &&
      pread((int)fd, guest_pointer(at, length), length, (off_t)offset) < 0) {
    int error = errno;
    guest_unmap(at, length);
    return -error;
  }
  return (int64_t)at;
}

static _Noreturn void exit_guest(int status) {
  fflush(stdout);
  if (getenv("ISAKIT_STATS"))
    fprintf(runtime_log, "isakit-user: exit status %d\n", status);
  exit(status);
}

static int64_t dispatch(uint64_t number, const uint64_t *a) {
  switch (number) {
  case SYS_getcwd: {
    char *buffer = pointer(a[0], a[1]);
    if (!getcwd(buffer, a[1]))
      return -errno;
    return (int64_t)strlen(buffer) + 1;
  }
  case SYS_dup:
    return result(dup((int)a[0]));
  case SYS_dup3:
    return result(dup3((int)a[0], (int)a[1], (int)a[2]));
  case SYS_fcntl:
    switch (a[1]) {
    // The structures of locks and owners have the same layout on the guest and
    // the host.
    case F_GETLK:
    case F_SETLK:
    case F_SETLKW:
    case F_OFD_GETLK:
    case F_OFD_SETLK:
    case F_OFD_SETLKW:
      return result(
          fcntl((int)a[0], (int)a[1], pointer(a[2], sizeof(struct flock))));
    case F_GETOWN_EX:
    case F_SETOWN_EX:
      return result(fcntl((int)a[0], (int)a[1],
                          pointer(a[2], sizeof(struct f_owner_ex))));
    case F_GETFL: {
      int flags = fcntl((int)a[0], F_GETFL);
      return flags < 0 ? -errno : (int64_t)guest_flags(flags);
    }
    case F_SETFL:
      return result(fcntl((int)a[0], F_SETFL, open_flags(a[2])));
    default:
      return result(fcntl((int)a[0], (int)a[1], a[2]));
    }
  case SYS_ioctl:
    switch (a[1]) {
    case TCGETS:
      return result(ioctl((int)a[0], TCGETS, pointer(a[2], 60)));
    case TIOCGWINSZ:
      return result(
          ioctl((int)a[0], TIOCGWINSZ, pointer(a[2], sizeof(struct winsize))));
    default:
      return -ENOTTY;
    }
  case SYS_flock:
    return result(flock((int)a[0], (int)a[1]));
  case SYS_mkdirat:
    return result(mkdirat((int)a[0], string(a[1]), (mode_t)a[2]));
  case SYS_unlinkat:
    return result(unlinkat((int)a[0], string(a[1]), (int)a[2]));
  case SYS_symlinkat:
    return result(symlinkat(string(a[0]), (int)a[1], string(a[2])));
  case SYS_linkat:
    return result(
        linkat((int)a[0], string(a[1]), (int)a[2], string(a[3]), (int)a[4]));
  case SYS_renameat:
    return result(renameat((int)a[0], string(a[1]), (int)a[2], string(a[3])));
  case SYS_renameat2:
    return result(renameat2((int)a[0], string(a[1]), (int)a[2], string(a[3]),
                            (unsigned)a[4]));
  case SYS_truncate:
    return result(truncate(string(a[0]), (off_t)a[1]));
  case SYS_ftruncate:
    return result(ftruncate((int)a[0], (off_t)a[1]));
  case SYS_faccessat:
    return result(faccessat((int)a[0], string(a[1]), (int)a[2], 0));
  case SYS_chdir:
    return result(chdir(string(a[0])));
  case SYS_fchdir:
    return result(fchdir((int)a[0]));
  case SYS_fchmod:
    return result(fchmod((int)a[0], (mode_t)a[1]));
  case SYS_fchmodat:
    return result(fchmodat((int)a[0], string(a[1]), (mode_t)a[2], 0));
  case SYS_openat:
    return result(
        openat((int)a[0], string(a[1]), open_flags(a[2]), (mode_t)a[3]));
  case SYS_close:
    return result(close((int)a[0]));
  case SYS_pipe2:
    return result(pipe2(pointer(a[0], 8), open_flags(a[1])));
  case SYS_lseek:
    return result(lseek((int)a[0], (off_t)a[1], (int)a[2]));
  case SYS_read:
    return result(read((int)a[0], pointer(a[1], a[2]), a[2]));
  case SYS_write:
    return result(write((int)a[0], pointer(a[1], a[2]), a[2]));
  case SYS_readv:
  case SYS_writev: {
    struct iovec *v = vectors(a[1], a[2]);
    if (!v)
      return -EINVAL;
    int64_t r = number == SYS_readv ? result(readv((int)a[0], v, (int)a[2]))
                                    : result(writev((int)a[0], v, (int)a[2]));
    free(v);
    return r;
  }
  case SYS_pread64:
    return result(pread((int)a[0], pointer(a[1], a[2]), a[2], (off_t)a[3]));
  case SYS_pwrite64:
    return result(pwrite((int)a[0], pointer(a[1], a[2]), a[2], (off_t)a[3]));
  case SYS_readlinkat: {
    const char *path = string(a[1]);
    if (path && strcmp(path, "/proc/self/exe") == 0) {
      char real[PATH_MAX];
      if (!realpath(guest_path, real))
        return -errno;
      size_t n = strlen(real) < a[3] ? strlen(real) : a[3];
      memcpy(pointer(a[2], n), real, n);
      return (int64_t)n;
    }
    return result(readlinkat((int)a[0], path, pointer(a[2], a[3]), a[3]));
  }
  case SYS_newfstatat: {
    struct stat st;
    return put_stat(fstatat((int)a[0], string(a[1]), &st, (int)a[3]), &st,
                    a[2]);
  }
  case SYS_fstat: {
    struct stat st;
    return put_stat(fstat((int)a[0], &st), &st, a[1]);
  }
  case SYS_fsync:
    return result(fsync((int)a[0]));
  case SYS_fdatasync:
    return result(fdatasync((int)a[0]));
  case SYS_utimensat: {
    struct timespec times[2];
    const struct timespec *first = get_time(a[2], &times[0]);
    if (first)
      get_time(a[2] + 16, &times[1]);
    // Without a path, the file is that of the descriptor.
    if (!a[1])
      return result(futimens((int)a[0], first));
    return result(utimensat((int)a[0], string(a[1]), first, (int)a[3]));
  }
  case SYS_exit:
  case SYS_exit_group:
    exit_guest((int)a[0]);
  case SYS_set_tid_address:
    return getpid();
  case SYS_futex:
  case SYS_set_robust_list:
  case SYS_sched_yield:
  case SYS_mprotect:
    return 0;
  // Signal handlers are never called, so the program sees every signal with
  // its default action, no signal blocked, and no alternate stack.
  case SYS_rt_sigaction:
    if (a[2])
      memset(pointer(a[2], guest_abi.sigaction_size), 0,
             guest_abi.sigaction_size);
    return 0;
  case SYS_rt_sigprocmask:
    if (a[3] > 128)
      return -EINVAL;
    if (a[2])
      memset(pointer(a[2], a[3]), 0, a[3]);
    return 0;
  case SYS_sigaltstack:
    if (a[1]) {
      size_t word = sizeof(guest_word);
      uint8_t *old = pointer(a[1], 3 * word);
      int disabled = SS_DISABLE;
      memset(old, 0, 3 * word);
      memcpy(old + word, &disabled, sizeof disabled);
    }
    return 0;
  case SYS_madvise:
    // Private anonymous pages read as zero after MADV_DONTNEED.
    if (a[2] == MADV_DONTNEED && guest_valid(a[0], a[1]))
      guest_zero(a[0], a[1]);
    return 0;
  case SYS_nanosleep: {
    struct timespec time;
    return result(nanosleep(get_time(a[0], &time), pointer(a[1], 16)));
  }
  case SYS_clock_gettime:
    return result(clock_gettime((clockid_t)a[0], pointer(a[1], 16)));
  case SYS_clock_getres:
    return result(clock_getres((clockid_t)a[0], pointer(a[1], 16)));
  case SYS_clock_nanosleep: {
    struct timespec time;
    return -clock_nanosleep((clockid_t)a[0], (int)a[1], get_time(a[2], &time),
                            pointer(a[3], 16));
  }
  case SYS_sched_getaffinity: {
    uint8_t *mask = pointer(a[2], a[1]);
    memset(mask, 0, a[1]);
    if (a[1])
      mask[0] = 1;
    return a[1] < 8 ? (int64_t)a[1] : 8;
  }
  case SYS_kill:
  case SYS_tkill:
  case SYS_tgkill: {
    uint64_t target = number == SYS_tgkill ? a[1] : a[0];
    if (target != (uint64_t)getpid() && !(number == SYS_kill && target == 0))
      return -ESRCH;
    int sig = (int)(number == SYS_tgkill ? a[2] : a[1]);
    // The signals whose default action is to do nothing.
    if (sig == 0 || sig == SIGCHLD || sig == SIGURG || sig == SIGWINCH ||
        sig == SIGCONT)
      return 0;
    fflush(stdout);
    fprintf(runtime_log, "isakit-user: the program raised signal %d\n", sig);
    exit(128 + sig);
  }
  case SYS_uname: {
    struct utsname *u = pointer(a[0], sizeof(struct utsname));
    memset(u, 0, sizeof *u);
    strcpy(u->sysname, "Linux");
    strcpy(u->nodename, "isakit");
    strcpy(u->release, "6.8.0");
    strcpy(u->version, "#1");
    strcpy(u->machine, guest_abi.machine);
    return 0;
  }
  case SYS_getrlimit:
    return result(getrlimit((int)a[0], pointer(a[1], 16)));
  case SYS_prlimit64:
    if (a[0] != 0 && a[0] != (uint64_t)getpid())
      return -ESRCH;
    if (a[3] && getrlimit((int)a[1], pointer(a[3], 16)) < 0)
      return -errno;
    return 0;
  case SYS_umask:
    return umask((mode_t)a[0]);
  case SYS_prctl:
    return -EINVAL;
  case SYS_gettimeofday:
    return result(gettimeofday(pointer(a[0], 16), NULL));
  case SYS_getpid:
  case SYS_gettid:
    return getpid();
  case SYS_getppid:
    return getppid();
  case SYS_getuid:
    return getuid();
  case SYS_geteuid:
    return geteuid();
  case SYS_getgid:
    return getgid();
  case SYS_getegid:
    return getegid();
  case SYS_sysinfo:
    return result(sysinfo(pointer(a[0], sizeof(struct sysinfo))));
  case SYS_brk:
    return (int64_t)guest_brk(a[0]);
  case SYS_munmap:
    if ((a[0] & (GUEST_PAGE - 1)) || a[1] == 0 || !guest_valid(a[0], a[1]))
      return -EINVAL;
    guest_unmap(a[0], a[1]);
    return 0;
  case SYS_mmap:
    return do_mmap(a[0], a[1], a[2], a[3], (int64_t)a[4], a[5]);
  case SYS_getrandom:
    return result(getrandom(pointer(a[0], a[1]), a[1], (unsigned)a[2]));
  case SYS_mremap:
  case SYS_clone:
  case SYS_clone3:
  case SYS_rseq:
    return -ENOSYS;
  case SYS_statx:
    // The structure has the same layout on every architecture.
    return result(statx((int)a[0], string(a[1]), (int)a[2], (unsigned)a[3],
                        pointer(a[4], sizeof(struct statx))));
  case SYS_getdents64:
    // The directory entries have the same layout on every architecture.
    return result(getdents64((int)a[0], pointer(a[1], a[2]), a[2]));
  default:
    if (number == guest_abi.flush_icache)
      return 0;
    if (guest_abi.arch_syscall) {
      int64_t value = guest_abi.arch_syscall(number, a);
      if (value != -ENOSYS)
        return value;
    }
    if (getenv("ISAKIT_STATS"))
      fprintf(runtime_log, "isakit-user: unsupported system call %llu\n",
              (unsigned long long)number);
    return -ENOSYS;
  }
}

void syscall_run(struct isakit_state *s) {
  (void)s;
  uint64_t number = guest_register(guest_abi.number_register);
  uint64_t args[6];
  for (unsigned i = 0; i < 6; ++i)
    args[i] = guest_register(guest_abi.argument_registers[i]);
  int64_t value;
  if (!guest_abi.translate_syscall ||
      !guest_abi.translate_syscall(&number, args, &value))
    value = dispatch(number, args);
  guest_set_register(guest_abi.result_register, (uint64_t)value);
}
