// Runs FXSAVE64 and FXRSTOR64 of the C model on a memory of 4096 bytes,
// checks the layout of the region that FXSAVE64 stores, and checks that
// FXRSTOR64 restores the state that FXSAVE64 stored over another state.
#include "model.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BASE 0x10000u
static unsigned char mem[4096];

static unsigned char *at(isakit_b64 a, unsigned n) {
  if (a < BASE || a + n > BASE + sizeof mem) {
    printf("access out of range %llx\n", (unsigned long long)a);
    exit(1);
  }
  return &mem[a - BASE];
}
#define RD(N, T)                                                               \
  ISAKIT_CUT_X86__Read_Memory_##N {                                            \
    unsigned char *p = at(a0, N / 8);                                          \
    T v = 0;                                                                   \
    for (int i = N / 8 - 1; i >= 0; i--) v = (v << 8) | p[i];                  \
    return v;                                                                  \
  }
#define WR(N)                                                                  \
  ISAKIT_CUT_X86__Write_Memory_##N {                                           \
    unsigned char *p = at(a0, N / 8);                                          \
    for (int i = 0; i < N / 8; i++) p[i] = (unsigned char)(a2 >> (8 * i));     \
  }
RD(32, isakit_b32)
RD(64, isakit_b64)
RD(80, isakit_b80)
RD(128, isakit_b128)
WR(32)
WR(64)
WR(128)

static unsigned long long r64(unsigned o) {
  unsigned long long v = 0;
  for (int i = 7; i >= 0; i--) v = (v << 8) | mem[0x40 + o + i];
  return v;
}

static void fill(struct isakit_state *s, unsigned seed) {
  srand(seed);
  for (int i = 0; i < 8; i++)
    for (int j = 0; j < 80; j += 16)
      s->FP87.e[i] = (s->FP87.e[i] << 16) | (rand() & 0xffff);
  for (int i = 0; i < 32; i++)
    for (int j = 0; j < 512; j += 16)
      s->ZMM.e[i] = (s->ZMM.e[i] << 16) | (rand() & 0xffff);
  s->FP87_Control = 0x037f ^ (rand() & 0x0c00);
  // TOP is 3, and the exception flags are clear.
  s->FP87_Status = 0x1800 | (rand() & 0x4700);
  s->FP87_FOP = rand() & 0x7ff;
  // FXRSTOR64 loads a canonical instruction pointer.
  unsigned long long fip = (unsigned long long)rand() << 32 | rand();
  s->FP87_FIP = (isakit_b64)((long long)(fip << 16) >> 16);
  s->FP87_FDP = ((isakit_b64)rand() << 32) | rand();
  s->MXCSR = 0x1f80 | (rand() & 0x7f3f);
  // Each register is valid or empty.
  s->FP87_Tag_Word = 0;
  for (int i = 0; i < 8; i++)
    if (rand() & 1)
      s->FP87_Tag_Word |= 3 << (2 * i);
}

static int run(struct isakit_state *s, unsigned modrm) {
  s->RIP = 0x400000;
  s->GPR.e[0] = BASE + 0x40;
  isakit_b120 instr = 0x48 | (0x0f << 8) | (0xae << 16) | (modrm << 24);
  isakit_outcome o = isakit_step(s, instr);
  if (o == ISAKIT_OUTCOME_Exception_X86__Event) {
    printf("exception %d\n", (int)s->payload.X86__Event.vector);
    exit(1);
  }
  if (o != ISAKIT_OUTCOME_Retired) {
    printf("outcome %s\n", isakit_outcome_names[o]);
    return 0;
  }
  return s->RIP == 0x400004;
}

int main(void) {
  static struct isakit_state a, b;
  memset(&a, 0, sizeof a);
  a.RFLAGS = 0x202;
  fill(&a, 1);
  b = a;
  if (!run(&a, 0x00))
    return 1;
  // The region has the control and status words, the abridged tag word with
  // a bit for each register that is not empty, and the mask of MXCSR.
  unsigned ftw = 0;
  for (int i = 0; i < 8; i++)
    if (((b.FP87_Tag_Word >> (2 * i)) & 3) != 3)
      ftw |= 1 << i;
  int ok = r64(0) == ((unsigned long long)b.FP87_FOP << 48 | (unsigned long long)ftw << 32 |
                      (unsigned)b.FP87_Status << 16 | (unsigned)b.FP87_Control) &&
           r64(8) == b.FP87_FIP && r64(16) == b.FP87_FDP &&
           r64(24) == (0xffffull << 32 | b.MXCSR) &&
           r64(32) == (unsigned long long)b.FP87.e[3] &&
           r64(40) == (unsigned long long)(b.FP87.e[3] >> 64) &&
           r64(160) == (unsigned long long)b.ZMM.e[0] &&
           r64(160 + 15 * 16 + 8) == (unsigned long long)(b.ZMM.e[15] >> 64);
  printf("layout %s\n", ok ? "ok" : "differs");
  // FXRSTOR64 restores the state that FXSAVE64 stored over another one.
  fill(&a, 2);
  for (int i = 0; i < 32; i++)
    a.ZMM.e[i] = (a.ZMM.e[i] >> 128 << 128) | (b.ZMM.e[i] & ~(isakit_b512)0 >> 384);
  for (int i = 0; i < 16; i++)
    a.ZMM.e[i] ^= 1;
  typeof(a.ZMM) upper = a.ZMM;
  if (!run(&a, 0x08))
    return 1;
  int same = a.FP87_Control == b.FP87_Control && a.FP87_Status == b.FP87_Status &&
             a.FP87_FOP == b.FP87_FOP && a.FP87_FIP == b.FP87_FIP &&
             a.FP87_FDP == b.FP87_FDP && a.MXCSR == b.MXCSR;
  for (int i = 0; i < 8; i++) {
    same &= a.FP87.e[i] == b.FP87.e[i];
    same &= (((a.FP87_Tag_Word >> (2 * i)) & 3) == 3) ==
            (((b.FP87_Tag_Word >> (2 * i)) & 3) == 3);
  }
  for (int i = 0; i < 32; i++)
    same &= a.ZMM.e[i] == (i < 16 ? (upper.e[i] ^ 1) : upper.e[i]);
  printf("round trip %s\n", same ? "ok" : "differs");
  return !(ok && same);
}
