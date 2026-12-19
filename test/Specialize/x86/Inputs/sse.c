// Runs SSE and SSE2 instructions of the C model, with the floating-point
// cuts of the runtime, and on the processor that runs the test, from the
// same registers and MXCSR, and compares the registers, the arithmetic flags,
// MXCSR, and whether the instruction raised #XM. The operands mix special
// values with random ones, and MXCSR has random rounding, flushing, and
// exception masks. The approximate reciprocals of the runtime and of the
// processor agree within the relative error that the instructions allow.
#define _GNU_SOURCE
#include "model.h"

#include <math.h>
#include <setjmp.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <ucontext.h>

// The registers of a case, in the layout that the native stub loads and
// stores. The model also fills the upper bits of the ZMM registers of xmm0
// and xmm1 with copies of upper, which it changes when the instruction does
// not preserve them.
struct regs {
  uint64_t xmm0[2], xmm1[2];
  uint64_t rax, rcx, mm0, mm1;
  uint32_t mxcsr, pad;
  uint64_t rflags;
  uint64_t upper;
};

struct instruction {
  const char *name;
  int element;
  unsigned char bytes[8];
  int length;
};

#define I(name, element, ...)                                                  \
  { name, element, {__VA_ARGS__}, sizeof((unsigned char[]){__VA_ARGS__}) }

// Each instruction has xmm0, eax or rax, or mm0 as its destination and
// xmm1, ecx or rcx, or mm1 as its source.
static const struct instruction instructions[] = {
    I("ADDPS", 32, 0x0f, 0x58, 0xc1),
    I("ADDPD", 64, 0x66, 0x0f, 0x58, 0xc1),
    I("ADDSS", 32, 0xf3, 0x0f, 0x58, 0xc1),
    I("ADDSD", 64, 0xf2, 0x0f, 0x58, 0xc1),
    I("SUBPS", 32, 0x0f, 0x5c, 0xc1),
    I("SUBPD", 64, 0x66, 0x0f, 0x5c, 0xc1),
    I("SUBSS", 32, 0xf3, 0x0f, 0x5c, 0xc1),
    I("SUBSD", 64, 0xf2, 0x0f, 0x5c, 0xc1),
    I("MULPS", 32, 0x0f, 0x59, 0xc1),
    I("MULPD", 64, 0x66, 0x0f, 0x59, 0xc1),
    I("MULSS", 32, 0xf3, 0x0f, 0x59, 0xc1),
    I("MULSD", 64, 0xf2, 0x0f, 0x59, 0xc1),
    I("DIVPS", 32, 0x0f, 0x5e, 0xc1),
    I("DIVPD", 64, 0x66, 0x0f, 0x5e, 0xc1),
    I("DIVSS", 32, 0xf3, 0x0f, 0x5e, 0xc1),
    I("DIVSD", 64, 0xf2, 0x0f, 0x5e, 0xc1),
    I("MINPS", 32, 0x0f, 0x5d, 0xc1),
    I("MINPD", 64, 0x66, 0x0f, 0x5d, 0xc1),
    I("MINSS", 32, 0xf3, 0x0f, 0x5d, 0xc1),
    I("MINSD", 64, 0xf2, 0x0f, 0x5d, 0xc1),
    I("MAXPS", 32, 0x0f, 0x5f, 0xc1),
    I("MAXPD", 64, 0x66, 0x0f, 0x5f, 0xc1),
    I("MAXSS", 32, 0xf3, 0x0f, 0x5f, 0xc1),
    I("MAXSD", 64, 0xf2, 0x0f, 0x5f, 0xc1),
    I("SQRTPS", 32, 0x0f, 0x51, 0xc1),
    I("SQRTPD", 64, 0x66, 0x0f, 0x51, 0xc1),
    I("SQRTSS", 32, 0xf3, 0x0f, 0x51, 0xc1),
    I("SQRTSD", 64, 0xf2, 0x0f, 0x51, 0xc1),
    I("RCPPS", 32, 0x0f, 0x53, 0xc1),
    I("RCPSS", 32, 0xf3, 0x0f, 0x53, 0xc1),
    I("RSQRTPS", 32, 0x0f, 0x52, 0xc1),
    I("RSQRTSS", 32, 0xf3, 0x0f, 0x52, 0xc1),
    I("CMPPS", 32, 0x0f, 0xc2, 0xc1, 0),
    I("CMPPD", 64, 0x66, 0x0f, 0xc2, 0xc1, 0),
    I("CMPSS", 32, 0xf3, 0x0f, 0xc2, 0xc1, 0),
    I("CMPSD", 64, 0xf2, 0x0f, 0xc2, 0xc1, 0),
    I("COMISS", 32, 0x0f, 0x2f, 0xc1),
    I("COMISD", 64, 0x66, 0x0f, 0x2f, 0xc1),
    I("UCOMISS", 32, 0x0f, 0x2e, 0xc1),
    I("UCOMISD", 64, 0x66, 0x0f, 0x2e, 0xc1),
    I("CVTDQ2PS", 0, 0x0f, 0x5b, 0xc1),
    I("CVTDQ2PD", 0, 0xf3, 0x0f, 0xe6, 0xc1),
    I("CVTPS2DQ", 32, 0x66, 0x0f, 0x5b, 0xc1),
    I("CVTTPS2DQ", 32, 0xf3, 0x0f, 0x5b, 0xc1),
    I("CVTPD2DQ", 64, 0xf2, 0x0f, 0xe6, 0xc1),
    I("CVTTPD2DQ", 64, 0x66, 0x0f, 0xe6, 0xc1),
    I("CVTPS2PD", 32, 0x0f, 0x5a, 0xc1),
    I("CVTPD2PS", 64, 0x66, 0x0f, 0x5a, 0xc1),
    I("CVTSS2SD", 32, 0xf3, 0x0f, 0x5a, 0xc1),
    I("CVTSD2SS", 64, 0xf2, 0x0f, 0x5a, 0xc1),
    I("CVTSI2SS r32", 0, 0xf3, 0x0f, 0x2a, 0xc1),
    I("CVTSI2SS r64", 0, 0xf3, 0x48, 0x0f, 0x2a, 0xc1),
    I("CVTSI2SD r32", 0, 0xf2, 0x0f, 0x2a, 0xc1),
    I("CVTSI2SD r64", 0, 0xf2, 0x48, 0x0f, 0x2a, 0xc1),
    I("CVTSS2SI r32", 32, 0xf3, 0x0f, 0x2d, 0xc1),
    I("CVTSS2SI r64", 32, 0xf3, 0x48, 0x0f, 0x2d, 0xc1),
    I("CVTTSS2SI r32", 32, 0xf3, 0x0f, 0x2c, 0xc1),
    I("CVTTSS2SI r64", 32, 0xf3, 0x48, 0x0f, 0x2c, 0xc1),
    I("CVTSD2SI r32", 64, 0xf2, 0x0f, 0x2d, 0xc1),
    I("CVTSD2SI r64", 64, 0xf2, 0x48, 0x0f, 0x2d, 0xc1),
    I("CVTTSD2SI r32", 64, 0xf2, 0x0f, 0x2c, 0xc1),
    I("CVTTSD2SI r64", 64, 0xf2, 0x48, 0x0f, 0x2c, 0xc1),
    I("CVTPI2PS", 0, 0x0f, 0x2a, 0xc1),
    I("CVTPI2PD", 0, 0x66, 0x0f, 0x2a, 0xc1),
    I("CVTPS2PI", 32, 0x0f, 0x2d, 0xc1),
    I("CVTTPS2PI", 32, 0x0f, 0x2c, 0xc1),
    I("CVTPD2PI", 64, 0x66, 0x0f, 0x2d, 0xc1),
    I("CVTTPD2PI", 64, 0x66, 0x0f, 0x2c, 0xc1),
};

#define COUNT (sizeof instructions / sizeof instructions[0])

static uint64_t random64(void) {
  return (uint64_t)rand() << 62 ^ (uint64_t)rand() << 31 ^ (uint64_t)rand();
}

// A value of a format with e exponent bits in n bits, which is special,
// near a boundary of the format or of the integers, or random. Values near
// the smallest normal and near one have fractions near zero or near all
// ones, so that their products and quotients land at the boundary between
// the subnormal and normal ranges.
static uint64_t value(int n) {
  int e = n == 32 ? 8 : 11, f = n - e - 1;
  int bias = (1 << (e - 1)) - 1, top = (1 << e) - 1;
  uint64_t sign = (uint64_t)(rand() & 1) << (n - 1);
  uint64_t mask = (UINT64_C(1) << f) - 1;
  uint64_t fraction = random64() & mask;
  uint64_t edge = rand() % 2 ? mask - rand() % 4 : (uint64_t)(rand() % 4);
  if (rand() % 4 == 0)
    fraction = edge;
  uint64_t exponent;
  switch (rand() % 14) {
  case 0:
    return sign;
  case 1:
    return sign | (uint64_t)top << f;
  case 2:
    return sign | (uint64_t)top << f | UINT64_C(1) << (f - 1) | fraction;
  case 3:
    return sign | (uint64_t)top << f | (fraction >> 1 | 1);
  case 4:
    return sign | (fraction >> (rand() % f) | (fraction == 0));
  case 5:
    exponent = 1 + rand() % 2;
    fraction = edge;
    break;
  case 6:
    exponent = top - 1 - rand() % 2;
    break;
  case 7:
    return random64() & (n == 64 ? ~UINT64_C(0) : 0xffffffff);
  case 8:
    exponent = bias - 1 + rand() % 2;
    fraction = edge;
    break;
  case 9:
    exponent = bias + rand() % 20;
    fraction &= ~UINT64_C(0) << (f - (rand() % 8));
    break;
  case 10:
    exponent = bias + (rand() & 1 ? 31 : 63) - 1 + rand() % 3;
    break;
  case 11:
    exponent = bias + bias / 2 - 2 + rand() % 5;
    break;
  case 12:
    exponent = bias / 2 - 2 + rand() % 5;
    break;
  default:
    exponent = 1 + rand() % (top - 1);
    fraction &= ~UINT64_C(0) << (rand() % f);
    break;
  }
  return sign | exponent << f | fraction;
}

static uint64_t operand(int element) {
  if (element == 64)
    return value(64);
  if (element == 32)
    return value(32) | value(32) << 32;
  switch (rand() % 4) {
  case 0:
    return random64();
  case 1:
    return (uint64_t)(int64_t)(int32_t)random64();
  case 2:
    return (uint64_t)(rand() % 2001 - 1000) << (rand() % 40);
  default:
    return (rand() & 1 ? UINT64_C(1) << 63 : UINT64_C(1) << 31) - 2 +
           rand() % 4;
  }
}

static void (*native)(struct regs *);
static const uint32_t hostMxcsr = 0x1f80;
static sigjmp_buf fault;
static struct regs faulted;

static void onFault(int signal, siginfo_t *info, void *context) {
  (void)signal;
  (void)info;
  ucontext_t *uc = context;
  faulted.mxcsr = uc->uc_mcontext.fpregs->mxcsr;
  memcpy(faulted.xmm0, uc->uc_mcontext.fpregs->_xmm[0].element, 16);
  siglongjmp(fault, 1);
}

// Builds the stub that loads the registers from its argument, runs an
// instruction, and stores the registers back.
static void build(const struct instruction *in) {
  static const char head[] =
      // ldmxcsr [rdi+0x40]
      "\x0f\xae\x57\x40"
      // movdqu xmm0, [rdi]
      "\xf3\x0f\x6f\x07"
      // movdqu xmm1, [rdi+0x10]
      "\xf3\x0f\x6f\x4f\x10"
      // mov rax, [rdi+0x20]
      "\x48\x8b\x47\x20"
      // mov rcx, [rdi+0x28]
      "\x48\x8b\x4f\x28"
      // movq mm0, [rdi+0x30]
      "\x0f\x6f\x47\x30"
      // movq mm1, [rdi+0x38]
      "\x0f\x6f\x4f\x38"
      // push 2, popfq
      "\x6a\x02\x9d";
  static const char tail[] =
      // movdqu [rdi], xmm0
      "\xf3\x0f\x7f\x07"
      // movdqu [rdi+0x10], xmm1
      "\xf3\x0f\x7f\x4f\x10"
      // mov [rdi+0x20], rax
      "\x48\x89\x47\x20"
      // mov [rdi+0x28], rcx
      "\x48\x89\x4f\x28"
      // movq [rdi+0x30], mm0
      "\x0f\x7f\x47\x30"
      // movq [rdi+0x38], mm1
      "\x0f\x7f\x4f\x38"
      // stmxcsr [rdi+0x40]
      "\x0f\xae\x5f\x40"
      // pushfq, pop rax
      "\x9c\x58"
      // mov [rdi+0x48], rax
      "\x48\x89\x47\x48"
      // emms, ret
      "\x0f\x77\xc3";
  unsigned char *code = (unsigned char *)native;
  memcpy(code, head, sizeof head - 1);
  memcpy(code + sizeof head - 1, in->bytes, in->length);
  memcpy(code + sizeof head - 1 + in->length, tail, sizeof tail - 1);
  __builtin___clear_cache((char *)code, (char *)code + 256);
}

static int vector;

ISAKIT_CUT_Handle_Exception {
  (void)s;
  (void)a1;
  (void)a2;
  if (vector < 0)
    vector = a0;
}

// Runs an instruction of the model from the registers, and returns the
// vector of the exception that it raised, or -1.
static int model(const struct instruction *in, struct regs *r) {
  static struct isakit_state s;
  memset(&s, 0, sizeof s);
  s.RFLAGS = 0x202;
  s.RIP = 0x400000;
  s.GPR.e[0] = r->rax;
  s.GPR.e[1] = r->rcx;
  isakit_b512 upper = 0;
  for (int i = 0; i < 6; i++)
    upper = upper << 64 | r->upper;
  upper <<= 128;
  s.ZMM.e[0] = upper | (isakit_b512)r->xmm0[1] << 64 | r->xmm0[0];
  s.ZMM.e[1] = upper | (isakit_b512)r->xmm1[1] << 64 | r->xmm1[0];
  s.FP87.e[0] = (isakit_b80)0xffff << 64 | r->mm0;
  s.FP87.e[1] = (isakit_b80)0xffff << 64 | r->mm1;
  s.MXCSR = r->mxcsr;
  isakit_b120 window = 0;
  for (int i = in->length - 1; i >= 0; i--)
    window = window << 8 | in->bytes[i];
  vector = -1;
  isakit_outcome o = isakit_step(&s, window);
  if (o != ISAKIT_OUTCOME_Retired) {
    printf("%s: outcome %s\n", in->name, isakit_outcome_names[o]);
    exit(1);
  }
  r->rax = s.GPR.e[0];
  r->rcx = s.GPR.e[1];
  r->xmm0[0] = (uint64_t)s.ZMM.e[0];
  r->xmm0[1] = (uint64_t)(s.ZMM.e[0] >> 64);
  r->xmm1[0] = (uint64_t)s.ZMM.e[1];
  r->xmm1[1] = (uint64_t)(s.ZMM.e[1] >> 64);
  r->mm0 = (uint64_t)s.FP87.e[0];
  r->mm1 = (uint64_t)s.FP87.e[1];
  r->mxcsr = s.MXCSR;
  r->rflags = s.RFLAGS;
  if (s.ZMM.e[0] >> 128 << 128 != upper || s.ZMM.e[1] >> 128 << 128 != upper)
    r->upper = ~r->upper;
  return vector;
}

static void print(const char *label, const struct regs *r, bool raised) {
  printf("  %s: xmm0 %016llx%016llx rax %016llx mm0 %016llx mxcsr %04x "
         "flags %03llx%s\n",
         label, (unsigned long long)r->xmm0[1], (unsigned long long)r->xmm0[0],
         (unsigned long long)r->rax, (unsigned long long)r->mm0, r->mxcsr,
         (unsigned long long)(r->rflags & 0x8d5), raised ? " #XM" : "");
}

static float as_float(uint32_t bits) {
  float f;
  memcpy(&f, &bits, sizeof f);
  return f;
}

// Whether two approximate reciprocals of 32 bits agree, which they do when
// they are equal or when they differ by less than 2^-11 relative to the
// second, twice the error that each may have.
static bool close_reciprocal(uint32_t a, uint32_t b) {
  float x = as_float(a), y = as_float(b);
  if (a == b)
    return true;
  return isfinite(x) && isfinite(y) && (a >> 31) == (b >> 31) &&
         fabsf(x - y) < 0x1p-11f * fabsf(y);
}

// Whether the destinations of two runs agree, lane by lane within the error
// of the approximate reciprocals for RCP and RSQRT.
static bool same_destination(const struct instruction *in, const uint64_t *a,
                             const uint64_t *b) {
  if (strncmp(in->name, "RCP", 3) && strncmp(in->name, "RSQRT", 5))
    return !memcmp(a, b, 16);
  for (int i = 0; i < 4; ++i)
    if (!close_reciprocal((uint32_t)(a[i / 2] >> (32 * (i % 2))),
                          (uint32_t)(b[i / 2] >> (32 * (i % 2)))))
      return false;
  return true;
}

// Runs a case on the processor and on the model, and returns whether they
// agree, printing the case when it is one of the first differences of its
// instruction.
static bool compare(const struct instruction *in, struct regs start,
                    int mismatches) {
  build(in);
  struct regs hw = start, sim = start;
  bool hwRaised = false;
  if (sigsetjmp(fault, 1)) {
    hwRaised = true;
    hw = start;
    hw.mxcsr = faulted.mxcsr;
    memcpy(hw.xmm0, faulted.xmm0, 16);
  } else {
    native(&hw);
  }
  __asm__ volatile("ldmxcsr %0" : : "m"(hostMxcsr));
  int simVector = model(in, &sim);
  bool simRaised = simVector >= 0;

  // A faulting instruction leaves the registers other than MXCSR unchanged,
  // as hw holds them, and #XM is vector 19.
  bool same =
      hwRaised == simRaised && (!simRaised || simVector == 19) &&
      hw.mxcsr == sim.mxcsr && same_destination(in, sim.xmm0, hw.xmm0) &&
      !memcmp(hw.xmm1, sim.xmm1, 16) && hw.rax == sim.rax &&
      hw.rcx == sim.rcx && hw.mm0 == sim.mm0 && hw.mm1 == sim.mm1 &&
      (hw.rflags & 0x8d5) == (sim.rflags & 0x8d5) && hw.upper == sim.upper;
  if (!same && mismatches < 3) {
    printf("%s %02x: xmm0 %016llx%016llx xmm1 %016llx%016llx rcx "
           "%016llx mm1 %016llx mxcsr %04x\n",
           in->name, in->bytes[in->length - 1],
           (unsigned long long)start.xmm0[1], (unsigned long long)start.xmm0[0],
           (unsigned long long)start.xmm1[1], (unsigned long long)start.xmm1[0],
           (unsigned long long)start.rcx, (unsigned long long)start.mm1,
           start.mxcsr);
    print("processor", &hw, hwRaised);
    print("model", &sim, simRaised);
  }
  return same;
}

// Cases at the boundary between the subnormal and normal ranges: results
// that are tiny but round to the smallest normal, with flushing to zero, and
// the reciprocal of 2^126, which RCPSS returns as zero.
static const struct {
  const char *name;
  uint64_t xmm0, xmm1;
  uint32_t mxcsr;
} regressions[] = {
    {"MULSS", 0x00400000, 0x3fffffff, 0x9f80},
    {"MULSS", 0x00800000, 0x3f7fffff, 0x9f80},
    {"DIVSS", 0x00800000, 0x3f800001, 0x9f80},
    {"MULSD", 0x0010000000000000, 0x3fefffffffffffff, 0x9f80},
    {"CVTSD2SS", 0, 0x380fffffe0000000, 0x9f80},
    {"RCPSS", 0, 0x7e800000, 0x1f80},
};

int main(int argc, char **argv) {
  int cases = argc > 1 ? atoi(argv[1]) : 2000;
  native = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (native == MAP_FAILED) {
    perror("mmap");
    return 1;
  }
  struct sigaction action = {0};
  action.sa_sigaction = onFault;
  action.sa_flags = SA_SIGINFO | SA_NODEFER;
  sigaction(SIGFPE, &action, NULL);
  srand(argc > 2 ? atoi(argv[2]) : 1);

  int total = 0, agree = 0;
  for (size_t r = 0; r < sizeof regressions / sizeof regressions[0]; r++)
    for (size_t i = 0; i < COUNT; i++) {
      if (strcmp(instructions[i].name, regressions[r].name))
        continue;
      struct regs start = {0};
      start.xmm0[0] = regressions[r].xmm0;
      start.xmm1[0] = regressions[r].xmm1;
      start.mxcsr = regressions[r].mxcsr;
      total++;
      agree += compare(&instructions[i], start, 0);
    }

  for (size_t i = 0; i < COUNT; i++) {
    struct instruction in = instructions[i];
    int mismatches = 0;
    for (int c = 0; c < cases; c++) {
      if (in.bytes[in.length - 3] == 0xc2)
        in.bytes[in.length - 1] = rand() % 8;
      struct regs start = {0};
      start.xmm0[0] = operand(in.element);
      start.xmm0[1] = operand(in.element);
      start.xmm1[0] = operand(in.element);
      start.xmm1[1] = operand(in.element);
      start.rcx = operand(0);
      start.rax = random64();
      start.mm0 = random64();
      start.upper = random64();
      start.mm1 = in.element ? random64() : operand(0);
      start.mxcsr = 0x1f80 | (rand() % 4) << 13;
      if (rand() % 2)
        start.mxcsr |= 0x8000;
      if (rand() % 2)
        start.mxcsr |= 0x40;
      for (int bit = 0; bit < 6; bit++)
        if (rand() % 12 == 0)
          start.mxcsr &= ~(0x80u << bit);
      if (rand() % 4 == 0)
        start.mxcsr |= rand() & 0x3f;
      total++;
      if (compare(&in, start, mismatches))
        agree++;
      else
        mismatches++;
    }
    if (mismatches)
      printf("%s: %d of %d cases differ\n", in.name, mismatches, cases);
  }
  printf("%d of %d cases agree\n", agree, total);
  return agree != total;
}
