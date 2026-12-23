//===- hwprobe.c - riscv_hwprobe of the RISC-V runtime --------------------===//
//
// Defines riscv_hwprobe, through which Linux programs find the extensions of
// the hart that the hardware capabilities have no bits for. The answers
// describe the hart of spec/riscv/user.yaml, with the floating-point
// extensions only when the model has their instructions, and use the keys
// and bits of the uapi header asm/hwprobe.h of Linux.
//
//===----------------------------------------------------------------------===//

#include "riscv.h"

#include <errno.h>
#include <string.h>

#define SYS_riscv_hwprobe 258

enum {
  KEY_MVENDORID = 0,
  KEY_MARCHID = 1,
  KEY_MIMPID = 2,
  KEY_BASE_BEHAVIOR = 3,
  KEY_IMA_EXT_0 = 4,
  KEY_CPUPERF_0 = 5,
  KEY_ZICBOZ_BLOCK_SIZE = 6,
  KEY_HIGHEST_VIRT_ADDRESS = 7,
  KEY_TIME_CSR_FREQ = 8,
  KEY_MISALIGNED_SCALAR_PERF = 9,
  KEY_MISALIGNED_VECTOR_PERF = 10,
  KEY_VENDOR_EXT_THEAD_0 = 11,
  KEY_ZICBOM_BLOCK_SIZE = 12,
  KEY_VENDOR_EXT_SIFIVE_0 = 13,
  KEY_VENDOR_EXT_MIPS_0 = 14,
  KEY_ZICBOP_BLOCK_SIZE = 15,
  KEY_IMA_EXT_1 = 16,
};

#define BIT(n) (UINT64_C(1) << (n))

#define EXT_FD BIT(0)
#define EXT_C BIT(1)
#define EXT_ZBA BIT(3)
#define EXT_ZBB BIT(4)
#define EXT_ZBS BIT(5)
#define EXT_ZICBOZ BIT(6)
#define EXT_ZKT BIT(16)
#define EXT_ZFHMIN BIT(28)
#define EXT_ZIHINTNTL BIT(29)
#define EXT_ZFA BIT(32)
#define EXT_ZICOND BIT(35)
#define EXT_ZIHINTPAUSE BIT(36)
#define EXT_ZIMOP BIT(42)
#define EXT_ZCA BIT(43)
#define EXT_ZCB BIT(44)
#define EXT_ZCD BIT(45)
#define EXT_ZCF BIT(46)
#define EXT_ZCMOP BIT(47)
#define EXT_ZAWRS BIT(48)
#define EXT_ZICNTR BIT(50)
#define EXT_ZIHPM BIT(51)
#define EXT_ZICBOM BIT(55)
#define EXT_ZAAMO BIT(56)
#define EXT_ZALRSC BIT(57)
#define EXT_ZICBOP BIT(60)

#if defined(ISAKIT_CUT_riscv_f32Add) && defined(ISAKIT_CUT_riscv_f64Add)
// Only RV32 has the compressed loads and stores of Zcf.
#define EXT_FLOAT (EXT_FD | EXT_ZCD | (ISAKIT_STATE_PC == 32 ? EXT_ZCF : 0))
#else
#define EXT_FLOAT 0
#endif
#ifdef ISAKIT_CUT_riscv_f16ToF32
#define EXT_HALF EXT_ZFHMIN
#else
#define EXT_HALF 0
#endif
#ifdef ISAKIT_CUT_riscv_f64roundToInt
#define EXT_ZFA_IF_PRESENT EXT_ZFA
#else
#define EXT_ZFA_IF_PRESENT 0
#endif

static const uint64_t ima_ext_0 =
    EXT_C | EXT_ZBA | EXT_ZBB | EXT_ZBS | EXT_ZICBOZ | EXT_ZKT | EXT_ZIHINTNTL |
    EXT_ZICOND | EXT_ZIHINTPAUSE | EXT_ZIMOP | EXT_ZCA | EXT_ZCB | EXT_ZCMOP |
    EXT_ZAWRS | EXT_ZICNTR | EXT_ZIHPM | EXT_ZICBOM | EXT_ZAAMO | EXT_ZALRSC |
    EXT_ZICBOP | EXT_FLOAT | EXT_HALF | EXT_ZFA_IF_PRESENT;

// The cache blocks are 64 bytes, and the model performs misaligned scalar
// accesses directly.
#define CACHE_BLOCK_SIZE 64
#define MISALIGNED_FAST 3
#define MISALIGNED_VECTOR_UNSUPPORTED 4

// Finds the value of a key, and returns whether the key is known.
static int probe(int64_t key, uint64_t *value) {
  switch (key) {
  case KEY_MVENDORID:
  case KEY_MARCHID:
  case KEY_MIMPID:
  case KEY_VENDOR_EXT_THEAD_0:
  case KEY_VENDOR_EXT_SIFIVE_0:
  case KEY_VENDOR_EXT_MIPS_0:
  case KEY_IMA_EXT_1:
    *value = 0;
    return 1;
  case KEY_BASE_BEHAVIOR:
    *value = 1;
    return 1;
  case KEY_IMA_EXT_0:
    *value = ima_ext_0;
    return 1;
  case KEY_CPUPERF_0:
  case KEY_MISALIGNED_SCALAR_PERF:
    *value = MISALIGNED_FAST;
    return 1;
  case KEY_MISALIGNED_VECTOR_PERF:
    *value = MISALIGNED_VECTOR_UNSUPPORTED;
    return 1;
  case KEY_ZICBOZ_BLOCK_SIZE:
  case KEY_ZICBOM_BLOCK_SIZE:
  case KEY_ZICBOP_BLOCK_SIZE:
    *value = CACHE_BLOCK_SIZE;
    return 1;
  case KEY_HIGHEST_VIRT_ADDRESS:
    *value = GUEST_SIZE - 1;
    return 1;
  case KEY_TIME_CSR_FREQ:
    *value = GUEST_TIMEBASE;
    return 1;
  default:
    return 0;
  }
}

// The arguments are the key and value pairs, their count, the size of the
// CPU set and the set, and the flags. As in Linux, a null set of size 0
// selects every CPU, any other set must hold CPU 0, the only one, nonzero
// flags, including RISCV_HWPROBE_WHICH_CPUS, return -EINVAL, and a pair with
// an unknown key gets the key -1 and the value 0.
static int64_t hwprobe(const uint64_t *args) {
  uint64_t address = args[0], count = args[1];
  uint64_t set_size = args[2], set = args[3];
  if ((uint32_t)args[4] != 0)
    return -EINVAL;
  if (set_size != 0 || set != 0) {
    if (set_size == 0)
      return -EINVAL;
    if (set == 0 || !guest_valid(set, 1))
      return -EFAULT;
    if ((*(const uint8_t *)guest_pointer(set, 1) & 1) == 0)
      return -EINVAL;
  }
  if (count == 0)
    return 0;
  if (address == 0 || count > GUEST_SIZE / 16 ||
      !guest_valid(address, count * 16))
    return -EFAULT;
  uint8_t *pairs = guest_pointer(address, count * 16);
  for (uint64_t i = 0; i < count; ++i) {
    int64_t key;
    uint64_t value;
    memcpy(&key, pairs + 16 * i, 8);
    if (!probe(key, &value)) {
      key = -1;
      value = 0;
    }
    memcpy(pairs + 16 * i, &key, 8);
    memcpy(pairs + 16 * i + 8, &value, 8);
  }
  return 0;
}

int64_t riscv_syscall(uint64_t number, const uint64_t *args) {
  if (number == SYS_riscv_hwprobe)
    return hwprobe(args);
  return -ENOSYS;
}
