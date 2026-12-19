// Runs x87 instructions of the C model, with the x87 cuts of the runtime, and
// on the processor that runs the test, from the same ST(0), ST(1), and
// control word, and compares the status word, the registers that are not
// empty, and the arithmetic flags. The operands mix special values, values
// near the boundaries of the format, and random ones, and the control word
// has a random precision and rounding control and sometimes an unmasked
// exception. A tiny remainder of FPREM or FPREM1 whose divisor is infinite,
// which the SDM returns unchanged, is left out. The transcendental
// operations take operands in the domains where the processor defines them,
// their results agree within 2^-60 relative, and the status words agree
// except C1, which the processor computes in its own way.
#include "model.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

// The domains of the operands of the transcendental operations.
enum domain { ANY, ANGLE, UNIT, LOGARITHM, LOGARITHM1, ARCTANGENT };

struct instruction {
  const char *name;
  unsigned char bytes[2];
  enum domain domain;
};

static const struct instruction instructions[] = {
    {"FADD", {0xd8, 0xc1}},
    {"FSUB", {0xd8, 0xe1}},
    {"FSUBR", {0xd8, 0xe9}},
    {"FMUL", {0xd8, 0xc9}},
    {"FDIV", {0xd8, 0xf1}},
    {"FDIVR", {0xd8, 0xf9}},
    {"FSQRT", {0xd9, 0xfa}},
    {"FPREM", {0xd9, 0xf8}},
    {"FPREM1", {0xd9, 0xf5}},
    {"FRNDINT", {0xd9, 0xfc}},
    {"FSCALE", {0xd9, 0xfd}},
    {"FXTRACT", {0xd9, 0xf4}},
    {"FCOM", {0xd8, 0xd1}},
    {"FUCOMI", {0xdb, 0xe9}},
    {"FCHS", {0xd9, 0xe0}},
    {"FSIN", {0xd9, 0xfe}, ANGLE},
    {"FCOS", {0xd9, 0xff}, ANGLE},
    {"FPTAN", {0xd9, 0xf2}, ANGLE},
    {"FSINCOS", {0xd9, 0xfb}, ANGLE},
    {"F2XM1", {0xd9, 0xf0}, UNIT},
    {"FYL2X", {0xd9, 0xf1}, LOGARITHM},
    {"FYL2XP1", {0xd9, 0xf9}, LOGARITHM1},
    {"FPATAN", {0xd9, 0xf3}, ARCTANGENT},
};

#define COUNT (sizeof instructions / sizeof instructions[0])

// The operands and the control word that the native stub loads, and the
// arithmetic flags and the image of FNSAVE that it stores.
struct regs {
  unsigned char st[2][10];
  uint16_t fcw;
  uint16_t pad;
  uint64_t rflags;
  unsigned char save[108];
};

static void (*native)(struct regs *);

// Builds the stub that loads ST(1) and ST(0), runs an instruction, and
// stores the flags and the state of the FPU.
static void build(const struct instruction *in) {
  static const char head[] =
      // fninit, fldcw [rdi+20]
      "\xdb\xe3\xd9\x6f\x14"
      // fld tbyte [rdi+10], fld tbyte [rdi]
      "\xdb\x6f\x0a\xdb\x2f"
      // push 2, popfq
      "\x6a\x02\x9d";
  static const char tail[] =
      // pushfq, pop rax, mov [rdi+24], rax
      "\x9c\x58\x48\x89\x47\x18"
      // fnsave [rdi+32], fninit, ret
      "\xdd\x77\x20\xdb\xe3\xc3";
  unsigned char *code = (unsigned char *)native;
  memcpy(code, head, sizeof head - 1);
  memcpy(code + sizeof head - 1, in->bytes, 2);
  memcpy(code + sizeof head + 1, tail, sizeof tail - 1);
  __builtin___clear_cache((char *)code, (char *)code + 256);
}

static int vector;

ISAKIT_CUT_Handle_Exception {
  (void)s;
  (void)a1;
  (void)a2;
  vector = a0;
}

static uint64_t random64(void) {
  return (uint64_t)rand() << 62 ^ (uint64_t)rand() << 31 ^ (uint64_t)rand();
}

static void value(unsigned char *out) {
  uint64_t significand = random64() | UINT64_C(1) << 63;
  int exponent = 1 + rand() % 0x7ffe;
  switch (rand() % 11) {
  case 0:
    significand = 0;
    exponent = 0;
    break;
  case 1:
    significand >>= 1 + rand() % 63;
    exponent = 0;
    break;
  case 2:
    significand = UINT64_C(1) << 63;
    exponent = 0x7fff;
    break;
  case 3:
    exponent = 0x7fff;
    significand |= UINT64_C(1) << 62;
    break;
  case 4:
    exponent = 0x3fff + rand() % 64 - 2;
    break;
  case 5:
    exponent = 0x3fff + rand() % 64 - 2;
    significand &= ~UINT64_C(0) << (63 - rand() % 64);
    break;
  case 6:
    exponent = 0x7ffe - rand() % 3;
    break;
  case 7:
    exponent = 1 + rand() % 3;
    break;
  case 8:
    significand &= ~(UINT64_C(1) << 63);
    break;
  default:
    break;
  }
  uint16_t top = (uint16_t)(exponent | (rand() & 1) << 15);
  memcpy(out, &significand, 8);
  memcpy(out + 8, &top, 2);
}

// A normal value whose magnitude is below 2^(limit - 0x3fff), and positive
// when positive is set.
static void bounded(unsigned char *out, int limit, bool positive) {
  uint64_t significand = random64() | UINT64_C(1) << 63;
  uint16_t top = (uint16_t)(limit - 1 - rand() % 40);
  if (!positive && rand() % 2)
    top |= 0x8000;
  memcpy(out, &significand, 8);
  memcpy(out + 8, &top, 2);
}

// The operands of an instruction, ST(0) and ST(1).
static void operands(enum domain domain, unsigned char st[2][10]) {
  switch (domain) {
  case ANY:
    value(st[0]);
    value(st[1]);
    break;
  case ANGLE:
  case UNIT:
    bounded(st[0], 0x3fff, false);
    value(st[1]);
    break;
  case LOGARITHM:
    bounded(st[0], 0x3fff + 1 + rand() % 60, true);
    bounded(st[1], 0x3fff + 20, false);
    break;
  case LOGARITHM1:
    bounded(st[0], 0x3fff - 2, false);
    bounded(st[1], 0x3fff + 20, false);
    break;
  case ARCTANGENT:
    bounded(st[0], 0x3fff + 20, false);
    bounded(st[1], 0x3fff + 20, false);
    break;
  }
}

// Whether two results agree, exactly or, for a transcendental operation,
// within 2^-60 relative. The long double of an x86-64 host is the 80-bit
// format.
static bool close_result(isakit_b80 a, isakit_b80 b, bool transcendental) {
  if (a == b)
    return true;
  if (!transcendental)
    return false;
  long double x = 0, y = 0;
  memcpy(&x, &a, 10);
  memcpy(&y, &b, 10);
  return isfinite(x) && isfinite(y) && fabsl(x - y) <= ldexpl(fabsl(y), -60);
}

static isakit_b80 to_bits(const unsigned char *v) {
  uint64_t significand;
  uint16_t top;
  memcpy(&significand, v, 8);
  memcpy(&top, v + 8, 2);
  return (isakit_b80)top << 64 | significand;
}

// Whether a case is a tiny remainder of a divisor that is infinite.
static bool skipped(const struct instruction *in, const struct regs *r) {
  uint16_t top0, top1;
  uint64_t significand1;
  memcpy(&top0, r->st[0] + 8, 2);
  memcpy(&top1, r->st[1] + 8, 2);
  memcpy(&significand1, r->st[1], 8);
  return in->bytes[0] == 0xd9 &&
         (in->bytes[1] == 0xf8 || in->bytes[1] == 0xf5) &&
         (top0 & 0x7fff) == 0 && (top1 & 0x7fff) == 0x7fff &&
         significand1 == UINT64_C(1) << 63;
}

int main(int argc, char **argv) {
  int cases = argc > 1 ? atoi(argv[1]) : 2000;
  native = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (native == MAP_FAILED) {
    perror("mmap");
    return 1;
  }
  srand(argc > 2 ? atoi(argv[2]) : 1);
  int total = 0, agree = 0;
  for (size_t i = 0; i < COUNT; ++i) {
    const struct instruction *in = &instructions[i];
    build(in);
    int mismatches = 0;
    for (int c = 0; c < cases; ++c) {
      struct regs r;
      memset(&r, 0, sizeof r);
      operands(in->domain, r.st);
      static const uint16_t precisions[] = {0x000, 0x200, 0x300};
      r.fcw = (uint16_t)(0x7f | precisions[rand() % 3] | (rand() % 4) << 10);
      if (rand() % 4 == 0)
        r.fcw &= (uint16_t) ~(1u << (rand() % 6));
      if (skipped(in, &r))
        continue;
      native(&r);

      // ST(0) and ST(1) are the physical registers 6 and 7 after two loads.
      static struct isakit_state s;
      memset(&s, 0, sizeof s);
      s.RFLAGS = 0x202;
      s.RIP = 0x400000;
      s.FP87_Control = r.fcw;
      s.FP87_Status = 6 << 11;
      s.FP87_Tag_Word = 0x0fff;
      s.FP87.e[6] = to_bits(r.st[0]);
      s.FP87.e[7] = to_bits(r.st[1]);
      isakit_b120 window = (isakit_b120)in->bytes[1] << 8 | in->bytes[0];
      vector = -1;
      isakit_outcome o = isakit_step(&s, window);

      uint16_t status, tags;
      memcpy(&status, r.save + 4, 2);
      memcpy(&tags, r.save + 8, 2);
      unsigned top = (unsigned)(s.FP87_Status >> 11) & 7;
      bool transcendental = in->domain != ANY;
      uint16_t ignored = transcendental ? 0x0200 : 0;
      bool same = o == ISAKIT_OUTCOME_Retired && vector < 0 &&
                  ((uint16_t)s.FP87_Status & ~ignored) == (status & ~ignored) &&
                  (s.RFLAGS & 0x8d5) == (r.rflags & 0x8d5);
      for (unsigned k = 0; k < 8; ++k)
        if (((tags >> (2 * ((top + k) & 7))) & 3) != 3 &&
            !close_result(s.FP87.e[(top + k) & 7],
                          to_bits(r.save + 28 + 10 * k), transcendental))
          same = false;
      ++total;
      if (same) {
        ++agree;
        continue;
      }
      if (mismatches++ < 3) {
        isakit_b80 x = to_bits(r.st[0]), y = to_bits(r.st[1]);
        isakit_b80 hw = to_bits(r.save + 28), model = s.FP87.e[top];
        printf("%s fcw %04x: st0 %04x:%016llx st1 %04x:%016llx\n", in->name,
               r.fcw, (unsigned)(x >> 64), (unsigned long long)x,
               (unsigned)(y >> 64), (unsigned long long)y);
        printf("  processor: status %04x st0 %04x:%016llx flags %03llx\n",
               status, (unsigned)(hw >> 64), (unsigned long long)hw,
               (unsigned long long)(r.rflags & 0x8d5));
        printf("  model: status %04x st0 %04x:%016llx flags %03llx\n",
               (unsigned)s.FP87_Status, (unsigned)(model >> 64),
               (unsigned long long)model,
               (unsigned long long)(s.RFLAGS & 0x8d5));
      }
    }
    if (mismatches)
      printf("%s: %d of %d cases differ\n", in->name, mismatches, cases);
  }
  printf("%d of %d cases agree\n", agree, total);
  return agree != total;
}
