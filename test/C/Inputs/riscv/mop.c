// A freestanding program for the may-be-operations of Zimop and Zcmop on a
// hart without the control-flow integrity extensions, where the words of
// SSPUSH, SSPOPCHK, SSRDP, C.SSPUSH, C.SSPOPCHK, and LPAD run as the
// may-be-operations and AUIPC that they take. A MOP.R or MOP.RR writes 0 to
// its destination, and the others change nothing.
typedef unsigned long u64;

static long sys3(long n, long a, long b, long c) {
  register long a0 asm("a0") = a;
  register long a1 asm("a1") = b;
  register long a2 asm("a2") = c;
  register long a7 asm("a7") = n;
  asm volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a7) : "memory");
  return a0;
}

static char buffer[1024];
static int used;

static void put(const char *s) {
  while (*s)
    buffer[used++] = *s++;
}

static void line(const char *name, u64 v) {
  put(name);
  put(" ");
  char digits[17];
  for (int i = 15; i >= 0; --i, v >>= 4)
    digits[i] = "0123456789abcdef"[v & 15];
  digits[16] = 0;
  put(digits);
  put("\n");
}

#define MOP_R(n, rd, rs1)                                                      \
  (0x81c04073u | ((n) >> 4 & 1) << 30 | ((n) >> 2 & 3) << 26 |                 \
   ((n) & 3) << 20 | (rs1) << 15 | (rd) << 7)
#define MOP_RR(n, rd, rs1, rs2)                                                \
  (0x82004073u | ((n) >> 2 & 1) << 30 | ((n) & 3) << 26 | (rs2) << 20 |        \
   (rs1) << 15 | (rd) << 7)
#define C_MOP(n) (0x6001u | (n) << 7)

// Runs one 32-bit word with a0 holding a pattern, and returns a0.
#define WORD(word)                                                             \
  ({                                                                           \
    register u64 r asm("a0") = 0x1234;                                         \
    asm volatile(".4byte %1" : "+r"(r) : "i"(word));                           \
    r;                                                                         \
  })

// Runs one 16-bit word with a0 holding a pattern, and returns a0.
#define HALF(word)                                                             \
  ({                                                                           \
    register u64 r asm("a0") = 0x1234;                                         \
    asm volatile(".2byte %1" : "+r"(r) : "i"(word));                           \
    r;                                                                         \
  })

int main(void) {
  line("mop.r.0", WORD(MOP_R(0, 10, 11)));
  line("mop.r.17", WORD(MOP_R(17, 10, 11)));
  line("mop.r.31", WORD(MOP_R(31, 10, 11)));
  line("mop.rr.0", WORD(MOP_RR(0, 10, 11, 12)));
  line("mop.rr.6", WORD(MOP_RR(6, 10, 11, 12)));
  line("ssrdp", WORD(MOP_R(28, 10, 0)));
  line("sspopchk", WORD(MOP_R(28, 0, 1)));
  line("sspush", WORD(MOP_RR(7, 0, 0, 1)));
  line("c.mop.3", HALF(C_MOP(3)));
  line("c.sspush", HALF(C_MOP(1)));
  line("c.sspopchk", HALF(C_MOP(5)));
  line("lpad", WORD(0x12345017u));
  sys3(64, 1, (long)buffer, used);
  return 0;
}
