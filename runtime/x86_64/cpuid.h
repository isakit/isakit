//===- cpuid.h - CPUID of the x86-64 runtimes -------------------*- C -*-===//
//
// The values that CPUID reports.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_X86_64_CPUID_H
#define ISAKIT_X86_64_CPUID_H

#include <stdint.h>

// The features that leaves 1 and 7 report, and the frequency of the time-stamp
// counter in Hz, a multiple of 25 MHz, or 0 to report none.
struct cpuid_features {
  uint32_t leaf1_ecx, leaf1_edx, leaf7_ebx;
  uint32_t tsc_frequency;
};

// The values of a leaf and subleaf, in the order EAX, EBX, ECX, and EDX.
struct cpuid {
  uint32_t r[4];
};

struct cpuid cpuid(const struct cpuid_features *features, uint32_t leaf,
                   uint32_t subleaf);

#endif // ISAKIT_X86_64_CPUID_H
