// RUN: %cc -Wall -Wextra -O2 -I %runtime -o %t/aslrt %s
// RUN: %t/aslrt

#include "aslrt.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
  // bv construction and masking
  assert(bv(8, 0xFF).val == 0xFF);
  assert(bv(4, 0xFF).val == 0xF);
  assert(bv(1, 3).val == 1);
  assert(bv(64, ~0ULL).val == ~0ULL);

  // UInt / SInt
  assert(asl_UInt(bv(8, 200)) == 200);
  assert(asl_SInt(bv(8, 200)) == -56);
  assert(asl_SInt(bv(8, 127)) == 127);
  assert(asl_SInt(bv(32, 0xFFFFFFFF)) == -1);

  // Zeros / Ones
  assert(asl_Zeros(8).val == 0);
  assert(asl_Ones(8).val == 0xFF);
  assert(asl_Ones(4).val == 0xF);
  assert(asl_IsZero(bv(8, 0)));
  assert(!asl_IsZero(bv(8, 1)));
  assert(asl_IsOnes(bv(4, 0xF)));

  // Slice
  assert(bv_slice(bv(32, 0xDEADBEEF), 15, 8).val == 0xBE);
  assert(bv_slice(bv(32, 0xDEADBEEF), 31, 16).val == 0xDEAD);
  assert(bv_slice(bv(32, 0x80000001), 31, 31).val == 1);
  assert(bv_slice(bv(32, 0x80000001), 0, 0).val == 1);

  // Set slice
  bv_t v = bv(32, 0);
  v = bv_set_slice(v, 15, 8, bv(8, 0xAB));
  assert(v.val == 0xAB00);

  // Concat
  bv_t hi = bv(4, 0xA);
  bv_t lo = bv(4, 0x5);
  assert(bv_concat(hi, lo).val == 0xA5);
  assert(bv_concat(hi, lo).len == 8);

  // ZeroExtend / SignExtend
  assert(asl_ZeroExtend(16, bv(8, 0xFF)).val == 0xFF);
  assert(asl_SignExtend(16, bv(8, 0xFF)).val == 0xFFFF);
  assert(asl_SignExtend(16, bv(8, 0x7F)).val == 0x7F);
  assert(asl_SignExtend(32, bv(8, 0x80)).val == 0xFFFFFF80);

  // Shifts
  assert(asl_LSL(bv(8, 1), 3).val == 8);
  assert(asl_LSR(bv(8, 0x80), 4).val == 8);
  assert(asl_ASR(bv(8, 0x80), 4).val == 0xF8);
  assert(asl_ROR(bv(8, 0x81), 4).val == 0x18);

  // BitCount
  assert(asl_BitCount(bv(8, 0xFF)) == 8);
  assert(asl_BitCount(bv(8, 0xA5)) == 4);

  // HighestSetBit / LowestSetBit
  assert(asl_HighestSetBit(bv(8, 0x80)) == 7);
  assert(asl_LowestSetBit(bv(8, 0x80)) == 7);
  assert(asl_HighestSetBit(bv(8, 0)) == -1);
  assert(asl_LowestSetBit(bv(8, 0)) == 8);

  // AddWithCarry
  asl_add_with_carry_t awc;

  // 1 + 1 = 2, no flags
  awc = asl_AddWithCarry(32, bv(32, 1), bv(32, 1), bv(1, 0));
  assert(awc.result.val == 2);
  assert(bv_get(awc.nzcv, 2) == 0); // Z=0

  // 0 + 0 = 0, Z flag set
  awc = asl_AddWithCarry(32, bv(32, 0), bv(32, 0), bv(1, 0));
  assert(awc.result.val == 0);
  assert(bv_get(awc.nzcv, 2) == 1); // Z=1

  // 0xFFFFFFFF + 1 = 0, C flag set
  awc = asl_AddWithCarry(32, bv(32, 0xFFFFFFFF), bv(32, 0), bv(1, 1));
  assert(awc.result.val == 0);
  assert(bv_get(awc.nzcv, 2) == 1); // Z=1
  assert(bv_get(awc.nzcv, 1) == 1); // C=1

  // 0x7FFFFFFF + 1 = 0x80000000, V flag set (signed overflow)
  awc = asl_AddWithCarry(32, bv(32, 0x7FFFFFFF), bv(32, 1), bv(1, 0));
  assert(awc.result.val == 0x80000000);
  assert(bv_get(awc.nzcv, 3) == 1); // N=1
  assert(bv_get(awc.nzcv, 0) == 1); // V=1

  // CPU state
  aslrt_state_t state;
  aslrt_init(&state);

  aslrt_X_set(&state, 0, bv(64, 42));
  assert(aslrt_X(&state, 64, 0).val == 42);
  assert(aslrt_X(&state, 32, 0).val == 42);
  assert(aslrt_X(&state, 64, 31).val == 0); // XZR

  aslrt_SP_set(&state, bv(64, 0x1000));
  assert(aslrt_SP(&state, 64).val == 0x1000);

  // Memory
  aslrt_Mem_set(&state, 32, 0x100, bv(32, 0xDEADBEEF));
  assert(aslrt_Mem(&state, 32, 0x100).val == 0xDEADBEEF);
  assert(aslrt_Mem(&state, 8, 0x100).val == 0xEF);
  assert(aslrt_Mem(&state, 16, 0x102).val == 0xDEAD);

  aslrt_free(&state);

  printf("all tests passed\n");
  return 0;
}
