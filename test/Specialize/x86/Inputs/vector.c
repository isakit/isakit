// Runs VZEROUPPER, VZEROALL, VPRORD, and VPRORQ of the C model and on the
// processor that runs the test from the same vector registers, mask
// registers, and memory, and compares the vector registers, the mask
// registers, the memory, and the length of the instruction. The operands,
// masks, immediates, and ignored prefix bits are random, and the instructions
// use every vector length, merging and zeroing masks, the vector registers 16
// to 31, and memory operands with compressed and full displacements, SIB
// bytes, broadcasts, and masked elements on an unmapped page.
#define _GNU_SOURCE
#include "model.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

// The registers of a case, in the layout that load_state and store_state
// read and write.
struct regs {
  uint64_t zmm[32][8];
  uint64_t k[8];
};

// load_state loads the vector registers and the mask registers 1 to 7 from
// the registers at rdi, and store_state stores them back. They follow no
// calling convention and change no other register.
#define LOAD(i) "vmovdqu64 " #i "*64(%rdi), %zmm" #i "\n"
#define STORE(i) "vmovdqu64 %zmm" #i ", " #i "*64(%rdi)\n"
#define LOADK(i) "kmovq 2048+" #i "*8(%rdi), %k" #i "\n"
#define STOREK(i) "kmovq %k" #i ", 2048+" #i "*8(%rdi)\n"
#define ALL(F)                                                                 \
  F(0) F(1) F(2) F(3) F(4) F(5) F(6) F(7) F(8) F(9) F(10) F(11) F(12) F(13)    \
      F(14) F(15) F(16) F(17) F(18) F(19) F(20) F(21) F(22) F(23) F(24) F(25)  \
          F(26) F(27) F(28) F(29) F(30) F(31)
#define MASKS(F) F(1) F(2) F(3) F(4) F(5) F(6) F(7)
__asm__(".text\n"
        "load_state:\n" ALL(LOAD) MASKS(LOADK) "ret\n"
        "store_state:\n" ALL(STORE) MASKS(STOREK) "ret\n");
extern void load_state(void);
extern void store_state(void);

// The memory of the operands, which an unmapped page follows.
#define MEMORY 4096
static unsigned char *memory;
static unsigned char *code;

ISAKIT_CUT_X86__Read_Memory_32 {
  isakit_b32 v;
  if (a0 < (uintptr_t)memory || a0 + 4 > (uintptr_t)memory + MEMORY) {
    printf("read out of range %llx\n", (unsigned long long)a0);
    exit(1);
  }
  memcpy(&v, (void *)(uintptr_t)a0, 4);
  return v;
}

ISAKIT_CUT_X86__Read_Memory_64 {
  isakit_b64 v;
  if (a0 < (uintptr_t)memory || a0 + 8 > (uintptr_t)memory + MEMORY) {
    printf("read out of range %llx\n", (unsigned long long)a0);
    exit(1);
  }
  memcpy(&v, (void *)(uintptr_t)a0, 8);
  return v;
}

// An instruction with the offset in memory of the base address in rsi, and,
// when its memory operand extends past memory, the mask register and the
// first element that the mask must leave out, or -1.
struct instruction {
  unsigned char bytes[16];
  int length;
  int base;
  int aaa;
  int masked_from;
};

static uint64_t random64(void) {
  return (uint64_t)rand() << 62 ^ (uint64_t)rand() << 31 ^ (uint64_t)rand();
}

// Returns VZEROUPPER, or VZEROALL with all set, in the two-byte or the
// three-byte VEX form, with random VEX.R, VEX.X, VEX.B, and VEX.W, which the
// instructions ignore.
static struct instruction vzero(bool all, bool vex2) {
  struct instruction in = {{0}, 0, MEMORY / 2, 0, -1};
  unsigned char *b = in.bytes;
  if (vex2) {
    *b++ = 0xc5;
    *b++ = (rand() & 1) << 7 | 0x78 | all << 2;
  } else {
    *b++ = 0xc4;
    *b++ = (rand() & 7) << 5 | 1;
    *b++ = (rand() & 1) << 7 | 0x78 | all << 2;
  }
  *b++ = 0x77;
  in.length = (int)(b - in.bytes);
  return in;
}

// Returns VPRORD, or VPRORQ with quad set, of a vector length (0 to 2) with
// a random destination, source, mask, and immediate, and random EVEX.R and
// EVEX.R', which the instructions ignore. A memory source is based on rsi
// with no displacement, a compressed displacement, or a full displacement,
// with or without a SIB byte, and broadcast at random. A memory source
// without broadcast may extend past memory, with a mask that leaves out the
// elements there. A zeroing mask requires a mask register other than k0.
static struct instruction vpror(bool quad, int length, bool memory_form) {
  struct instruction in = {{0}, 0, MEMORY / 2, 0, -1};
  unsigned char *b = in.bytes;
  int dest = rand() % 32, src = rand() % 32, aaa = rand() % 8;
  int z = aaa != 0 && rand() % 2;
  int broadcast = memory_form && rand() % 2;
  int rm = memory_form ? 6 : src;
  int element = quad ? 8 : 4, elements = (16 << length) / element;
  bool straddle = memory_form && !broadcast && aaa != 0 && rand() % 3 == 0;
  in.aaa = aaa;
  *b++ = 0x62;
  // R, X, B, and R' are inverted. X and B extend the source register of the
  // register form.
  *b++ = (rand() & 1) << 7 | !(rm & 16) << 6 | !(rm & 8) << 5 |
         (rand() & 1) << 4 | 1;
  *b++ = quad << 7 | (~dest & 15) << 3 | 1 << 2 | 1;
  *b++ = z << 7 | length << 5 | broadcast << 4 | !(dest & 16) << 3 | aaa;
  *b++ = 0x72;
  if (!memory_form) {
    *b++ = 0xc0 | (rm & 7);
  } else if (straddle) {
    in.masked_from = 1 + rand() % (elements - 1);
    in.base = MEMORY - in.masked_from * element;
    *b++ = 0x06;
  } else {
    int disp = rand() % 9 - 4;
    switch (rand() % 4) {
    case 0:
      *b++ = 0x06;
      break;
    case 1:
      *b++ = 0x46;
      *b++ = (unsigned char)disp;
      break;
    case 2:
      *b++ = 0x86;
      disp *= 8;
      memcpy(b, &disp, 4);
      b += 4;
      break;
    default:
      // [rsi] with a SIB byte without an index and a random scale.
      *b++ = 0x04;
      *b++ = (rand() & 3) << 6 | 0x26;
      break;
    }
  }
  *b++ = (unsigned char)rand();
  in.length = (int)(b - in.bytes);
  return in;
}

// Runs an instruction on the processor between load_state and store_state.
static void native(const struct instruction *in, struct regs *r) {
  unsigned char *p = code;
  uint64_t load = (uintptr_t)load_state, store = (uintptr_t)store_state;
  // mov rax, load_state, call rax
  *p++ = 0x48;
  *p++ = 0xb8;
  memcpy(p, &load, 8);
  p += 8;
  *p++ = 0xff;
  *p++ = 0xd0;
  memcpy(p, in->bytes, in->length);
  p += in->length;
  // mov rax, store_state, call rax, ret
  *p++ = 0x48;
  *p++ = 0xb8;
  memcpy(p, &store, 8);
  p += 8;
  *p++ = 0xff;
  *p++ = 0xd0;
  *p++ = 0xc3;
  __builtin___clear_cache((char *)code, (char *)p);
  ((void (*)(struct regs *, unsigned char *))code)(r, memory + in->base);
}

// Runs an instruction of the model and returns whether it retired with the
// length of the instruction.
static bool model(const struct instruction *in, struct regs *r) {
  static struct isakit_state s;
  memset(&s, 0, sizeof s);
  s.RFLAGS = 0x202;
  s.RIP = 0x400000;
  s.GPR.e[6] = (uintptr_t)(memory + in->base);
  for (int i = 0; i < 32; i++)
    for (int j = 7; j >= 0; j--)
      s.ZMM.e[i] = s.ZMM.e[i] << 64 | r->zmm[i][j];
  for (int i = 0; i < 8; i++)
    s.K.e[i] = r->k[i];
  isakit_b120 window = 0;
  for (int i = in->length - 1; i >= 0; i--)
    window = window << 8 | in->bytes[i];
  isakit_outcome o = isakit_step(&s, window);
  if (o != ISAKIT_OUTCOME_Retired) {
    printf("outcome %s\n", isakit_outcome_names[o]);
    return false;
  }
  for (int i = 0; i < 32; i++)
    for (int j = 0; j < 8; j++)
      r->zmm[i][j] = (uint64_t)(s.ZMM.e[i] >> (64 * j));
  for (int i = 0; i < 8; i++)
    r->k[i] = s.K.e[i];
  return s.RIP == 0x400000 + (uint64_t)in->length;
}

static void print(const char *label, const struct instruction *in) {
  printf("%s:", label);
  for (int i = 0; i < in->length; i++)
    printf(" %02x", in->bytes[i]);
  printf("\n");
}

// Runs a case on the processor and on the model from random registers and
// memory, and returns whether they agree.
static bool compare(const struct instruction *in) {
  struct regs start;
  for (int i = 0; i < 32; i++)
    for (int j = 0; j < 8; j++)
      start.zmm[i][j] = random64();
  start.k[0] = 0;
  for (int i = 1; i < 8; i++)
    start.k[i] = random64();
  if (in->masked_from >= 0)
    start.k[in->aaa] &= (UINT64_C(1) << in->masked_from) - 1;
  for (int i = 0; i < MEMORY; i++)
    memory[i] = (unsigned char)rand();
  static unsigned char before[MEMORY];
  memcpy(before, memory, MEMORY);
  struct regs hw = start, sim = start;
  native(in, &hw);
  if (memcmp(before, memory, MEMORY)) {
    print("processor writes memory", in);
    return false;
  }
  if (!model(in, &sim)) {
    print("model", in);
    return false;
  }
  if (memcmp(before, memory, MEMORY)) {
    print("model writes memory", in);
    return false;
  }
  for (int i = 0; i < 32; i++)
    if (memcmp(hw.zmm[i], sim.zmm[i], 64)) {
      print("differ", in);
      for (int j = 7; j >= 0; j--)
        printf("  zmm%d[%d]: start %016llx processor %016llx model %016llx\n",
               i, j, (unsigned long long)start.zmm[i][j],
               (unsigned long long)hw.zmm[i][j],
               (unsigned long long)sim.zmm[i][j]);
      return false;
    }
  if (memcmp(hw.k, sim.k, sizeof hw.k)) {
    print("differ in a mask register", in);
    return false;
  }
  return true;
}

int main(int argc, char **argv) {
  int per = argc > 1 ? atoi(argv[1]) : 200;
  memory = mmap(NULL, 2 * MEMORY, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (memory != MAP_FAILED)
    mprotect(memory + MEMORY, MEMORY, PROT_NONE);
  code = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
              MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (memory == MAP_FAILED || code == MAP_FAILED) {
    printf("mmap failed\n");
    return 1;
  }
  srand(1);
  int cases = 0, agree = 0, shown = 0;
  for (int n = 0; n < per; n++) {
    struct instruction ins[16];
    int count = 0;
    for (int all = 0; all < 2; all++)
      for (int vex2 = 0; vex2 < 2; vex2++)
        ins[count++] = vzero(all, vex2);
    for (int quad = 0; quad < 2; quad++)
      for (int length = 0; length < 3; length++)
        for (int mem = 0; mem < 2; mem++)
          ins[count++] = vpror(quad, length, mem);
    for (int i = 0; i < count; i++) {
      cases++;
      if (compare(&ins[i]))
        agree++;
      else if (++shown == 10)
        return 1;
    }
  }
  printf("%d of %d cases agree\n", agree, cases);
  return agree != cases;
}
