// A freestanding program for RV64IMA in user mode, with its own system calls.
typedef unsigned long u64;
typedef long i64;

static long sys3(long n, long a, long b, long c) {
  register long a0 asm("a0") = a;
  register long a1 asm("a1") = b;
  register long a2 asm("a2") = c;
  register long a7 asm("a7") = n;
  asm volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a7) : "memory");
  return a0;
}

void *memset(void *d, int c, u64 n) {
  unsigned char *p = d;
  while (n--)
    *p++ = (unsigned char)c;
  return d;
}

void *memcpy(void *d, const void *s, u64 n) {
  unsigned char *p = d;
  const unsigned char *q = s;
  while (n--)
    *p++ = *q++;
  return d;
}

static char buffer[4096];
static int used;

static void put(const char *s) {
  while (*s)
    buffer[used++] = *s++;
}

static void put_num(i64 v) {
  char digits[24];
  int n = 0;
  u64 u = v < 0 ? -(u64)v : (u64)v;
  do
    digits[n++] = (char)('0' + u % 10);
  while (u /= 10);
  if (v < 0)
    buffer[used++] = '-';
  while (n)
    buffer[used++] = digits[--n];
}

static void line(const char *name, i64 v) {
  put(name);
  put(" ");
  put_num(v);
  put("\n");
}

static int primes(int limit) {
  static unsigned char sieve[10000];
  int count = 0;
  for (int i = 2; i < limit; ++i) {
    if (sieve[i])
      continue;
    ++count;
    for (int j = 2 * i; j < limit; j += i)
      sieve[j] = 1;
  }
  return count;
}

static u64 collatz(u64 n) {
  u64 steps = 0;
  while (n != 1) {
    n = n & 1 ? 3 * n + 1 : n / 2;
    ++steps;
  }
  return steps;
}

static int fib(int n) { return n < 2 ? n : fib(n - 1) + fib(n - 2); }

static u64 read_time(void) {
  u64 time;
  asm volatile("rdtime %0" : "=r"(time));
  return time;
}

int main(int argc, char **argv) {
  (void)argv;
  u64 start = read_time();
  line("argc", argc);
  line("primes", primes(10000));
  line("collatz", (i64)collatz(837799));
  line("fib", fib(20));
  volatile i64 a = -123456789, b = 1000;
  line("div", a / b);
  line("rem", a % b);
  line("divu", (i64)((u64)a / (u64)b));
  line("mulh", (i64)(((__int128)a * 987654321987LL) >> 64));
  volatile unsigned char bytes[8] = {1, 2, 3, 4, 250, 6, 7, 8};
  line("lbu", bytes[4]);
  line("lb", (signed char)bytes[4]);
  line("lhu", *(volatile unsigned short *)&bytes[2]);
  line("lw", *(volatile int *)&bytes[4]);
  line("ld", *(volatile i64 *)bytes);
  static long counter;
  for (int i = 0; i < 10; ++i)
    __atomic_fetch_add(&counter, i, __ATOMIC_SEQ_CST);
  line("amoadd", counter);
  long expected = 45;
  int swapped = __atomic_compare_exchange_n(&counter, &expected, 99, 0,
                                            __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
  line("cas", swapped * 1000 + counter);
  int word = 5;
  line("amoorw", __atomic_fetch_or(&word, 8, __ATOMIC_RELAXED) * 100 + word);
  u64 cycles;
  asm volatile("rdcycle %0" : "=r"(cycles));
  line("counters", cycles > 0 && read_time() > start);
  asm volatile("fence rw, rw");
  // The hints of Zihintntl, c.ntl.all and ntl.all, which run as no-ops on a
  // hart without it.
  asm volatile(".2byte 0x9016");
  asm volatile(".4byte 0x00500033");
  sys3(64, 1, (long)buffer, used);
  return 3;
}
