//===- cpuid.c - CPUID of the x86-64 runtimes -----------------------------===//
//
// The values that CPUID reports.
//
//===----------------------------------------------------------------------===//

#include "cpuid.h"

// The maximum basic leaf, without and with a leaf of the frequency of the
// time-stamp counter, and the maximum extended leaf. The former replaces a leaf
// between them, as the processor does.
#define MAX_BASIC_LEAF 7
#define FREQUENCY_LEAF 0x15
#define MAX_EXTENDED_LEAF UINT32_C(0x80000008)

static uint32_t word(const char *text) {
  uint32_t w = 0;
  for (int i = 3; i >= 0; --i)
    w = w << 8 | (uint8_t)text[i];
  return w;
}

// An Intel processor of family 6 with a 32 KiB data cache and instruction
// cache, a 1 MiB second-level cache, and an 8 MiB third-level cache, each with
// lines of 64 bytes, which leaf 4 describes.
struct cpuid cpuid(const struct cpuid_features *features, uint32_t leaf,
                   uint32_t subleaf) {
  uint32_t max_leaf = features->tsc_frequency ? FREQUENCY_LEAF : MAX_BASIC_LEAF;
  static const char brand[48] = "isakit x86-64 model";
  struct cpuid c = {{0, 0, 0, 0}};
  if ((leaf > max_leaf && leaf < UINT32_C(0x80000000)) ||
      leaf > MAX_EXTENDED_LEAF)
    leaf = max_leaf;
  switch (leaf) {
  case 0:
    c.r[0] = max_leaf;
    c.r[1] = word("Genu");
    c.r[3] = word("ineI");
    c.r[2] = word("ntel");
    break;
  case 1:
    c.r[0] = 0x000006f6;
    c.r[1] = 0x00010800;
    c.r[2] = features->leaf1_ecx;
    c.r[3] = features->leaf1_edx;
    break;
  case 2:
    // One iteration, with the descriptor 0xff that refers to leaf 4.
    c.r[0] = 0x0000ff01;
    break;
  case 4: {
    // The type and level, the ways, and the sets of each cache.
    static const uint32_t caches[][3] = {
        {0x21, 8, 64}, {0x22, 8, 64}, {0x43, 16, 1024}, {0x63, 16, 8192}};
    if (subleaf < 4) {
      c.r[0] = caches[subleaf][0] | 0x100;
      c.r[1] = (caches[subleaf][1] - 1) << 22 | 63;
      c.r[2] = caches[subleaf][2] - 1;
    }
    break;
  }
  case 7:
    if (subleaf == 0)
      c.r[1] = features->leaf7_ebx;
    break;
  case FREQUENCY_LEAF:
    // The ratio of the frequency to that of a crystal of 25 MHz.
    c.r[0] = 1;
    c.r[1] = features->tsc_frequency / 25000000;
    c.r[2] = 25000000;
    break;
  case UINT32_C(0x80000000):
    c.r[0] = MAX_EXTENDED_LEAF;
    break;
  case UINT32_C(0x80000001):
    // SYSCALL, NX, and long mode.
    c.r[3] = UINT32_C(1) << 11 | UINT32_C(1) << 20 | UINT32_C(1) << 29;
    break;
  case UINT32_C(0x80000002):
  case UINT32_C(0x80000003):
  case UINT32_C(0x80000004):
    for (int i = 0; i < 4; ++i)
      c.r[i] = word(brand + 16 * (leaf - UINT32_C(0x80000002)) + 4 * i);
    break;
  case UINT32_C(0x80000008):
    // Physical and linear addresses of 48 bits.
    c.r[0] = 0x3030;
    break;
  default:
    break;
  }
  return c;
}
