//===- atomic.h - Atomic operations of the AArch64 runtimes -----*- C -*-===//
//
// Defines the cuts of the atomic operations of a model. A file that includes
// this header defines ATOMIC_POINTER(s, address, size, accdesc), which returns
// the host address of the memory of an atomic access.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_ATOMIC_H
#define ISAKIT_ATOMIC_H

#include <string.h>

// The arguments are the address, the value to compare with, the operand, and
// the access descriptor, and the result is the value before the operation.
#define MEM_ATOMIC(N)                                                          \
  ISAKIT_CUT_MemAtomic_##N {                                                   \
    void *memory = ATOMIC_POINTER(s, a0, N / 8, a3);                           \
    isakit_b##N old, value = a2;                                               \
    memcpy(&old, memory, N / 8);                                               \
    signed _BitInt(N) sold = (signed _BitInt(N))old;                           \
    signed _BitInt(N) sa2 = (signed _BitInt(N))a2;                             \
    switch (a3.modop) {                                                        \
    case ISAKIT_MemAtomicOp_ADD:                                               \
      value = old + a2;                                                        \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_BIC:                                               \
      value = old & ~a2;                                                       \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_EOR:                                               \
      value = old ^ a2;                                                        \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_ORR:                                               \
      value = old | a2;                                                        \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_SMAX:                                              \
      value = sold > sa2 ? old : a2;                                           \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_SMIN:                                              \
      value = sold < sa2 ? old : a2;                                           \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_UMAX:                                              \
      value = old > a2 ? old : a2;                                             \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_UMIN:                                              \
      value = old < a2 ? old : a2;                                             \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_SWP:                                               \
      break;                                                                   \
    case ISAKIT_MemAtomicOp_CAS:                                               \
      value = old == a1 ? a2 : old;                                            \
      break;                                                                   \
    default:                                                                   \
      fatal("unsupported atomic operation %d", (int)a3.modop);                 \
    }                                                                          \
    memcpy(memory, &value, N / 8);                                             \
    return old;                                                                \
  }

#ifdef ISAKIT_CUT_MemAtomic_8
MEM_ATOMIC(8)
#endif
#ifdef ISAKIT_CUT_MemAtomic_16
MEM_ATOMIC(16)
#endif
#ifdef ISAKIT_CUT_MemAtomic_32
MEM_ATOMIC(32)
#endif
#ifdef ISAKIT_CUT_MemAtomic_64
MEM_ATOMIC(64)
#endif
#ifdef ISAKIT_CUT_MemAtomic_128
MEM_ATOMIC(128)
#endif

#endif // ISAKIT_ATOMIC_H
