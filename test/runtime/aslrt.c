// RUN: %cc -Wall -Wextra -O2 -I %runtime -o %t/aslrt %s
// RUN: %t/aslrt

#include "aslrt.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
  // Masking
  assert((UINT64_C(0xFF) & BV_MASK(8)) == 0xFF);
  assert((UINT64_C(0xFF) & BV_MASK(4)) == 0xF);
  assert((UINT64_C(3) & BV_MASK(1)) == 1);
  assert(BV_MASK(64) == ~UINT64_C(0));

  // UInt / SInt
  assert(asl_UInt(200) == 200);
  assert(asl_SInt(200, 8) == -56);
  assert(asl_SInt(127, 8) == 127);
  assert(asl_SInt(0xFFFFFFFF, 32) == -1);

  // Zeros / Ones
  assert(asl_Zeros(8) == 0);
  assert(asl_Ones(8) == 0xFF);
  assert(asl_Ones(4) == 0xF);
  assert(asl_IsZero(0));
  assert(!asl_IsZero(1));
  assert(asl_IsOnes(0xF, 4));

  // Slice
  assert(bv_slice(0xDEADBEEF, 15, 8) == 0xBE);
  assert(bv_slice(0xDEADBEEF, 31, 16) == 0xDEAD);
  assert(bv_slice(0x80000001, 31, 31) == 1);
  assert(bv_slice(0x80000001, 0, 0) == 1);

  // Set slice
  uint64_t v = 0;
  v = bv_set_slice(v, 32, 15, 8, 0xAB);
  assert(v == 0xAB00);

  // Concat
  uint64_t hi = 0xA;
  uint64_t lo = 0x5;
  assert(bv_concat(hi, 4, lo, 4) == 0xA5);

  // ZeroExtend / SignExtend
  assert(asl_ZeroExtend(0xFF, 16) == 0xFF);
  assert(asl_SignExtend(0xFF, 8, 16) == 0xFFFF);
  assert(asl_SignExtend(0x7F, 8, 16) == 0x7F);
  assert(asl_SignExtend(0x80, 8, 32) == 0xFFFFFF80);

  // Shifts
  assert(asl_LSL(1, 8, 3) == 8);
  assert(asl_LSR(0x80, 8, 4) == 8);
  assert(asl_ASR(0x80, 8, 4) == 0xF8);
  assert(asl_ROR(0x81, 8, 4) == 0x18);

  // BitCount
  assert(asl_BitCount(0xFF) == 8);
  assert(asl_BitCount(0xA5) == 4);

  // HighestSetBit / LowestSetBit
  assert(asl_HighestSetBit(0x80) == 7);
  assert(asl_LowestSetBit(0x80, 8) == 7);
  assert(asl_HighestSetBit(0) == -1);
  assert(asl_LowestSetBit(0, 8) == 8);

  // CPU state
  aslrt_state_t state;
  aslrt_init(&state);

  aslrt_X_set(&state, 0, 42);
  assert(aslrt_X(&state, 0) == 42);
  assert(aslrt_X(&state, 31) == 0); // XZR

  aslrt_SP_set(&state, 0x1000);
  assert(aslrt_SP(&state) == 0x1000);

  // Memory
  aslrt_Mem_set(&state, 32, 0x100, 0xDEADBEEF);
  assert(aslrt_Mem(&state, 32, 0x100) == 0xDEADBEEF);
  assert(aslrt_Mem(&state, 8, 0x100) == 0xEF);
  assert(aslrt_Mem(&state, 16, 0x102) == 0xDEAD);

  aslrt_free(&state);

  printf("all tests passed\n");
  return 0;
}
