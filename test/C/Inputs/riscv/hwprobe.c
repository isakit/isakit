// A freestanding program that asks riscv_hwprobe for every key and a key that
// does not exist, and prints each pair, and then prints the results of calls
// with no pairs, with CPU sets, without pairs, and with flags.
typedef unsigned long u64;

static long syscall5(long n, long a, long b, long c, long d, long e) {
  register long a0 asm("a0") = a;
  register long a1 asm("a1") = b;
  register long a2 asm("a2") = c;
  register long a3 asm("a3") = d;
  register long a4 asm("a4") = e;
  register long a7 asm("a7") = n;
  asm volatile("ecall"
               : "+r"(a0)
               : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a7)
               : "memory");
  return a0;
}

static char buffer[1024];
static int used;

static void put(const char *s) {
  while (*s)
    buffer[used++] = *s++;
}

static void put_hex(u64 v) {
  char digits[17];
  for (int i = 15; i >= 0; --i, v >>= 4)
    digits[i] = "0123456789abcdef"[v & 15];
  digits[16] = 0;
  put(digits);
}

static void status(const char *name, long value) {
  put(name);
  put(" ");
  put_hex((u64)value);
  put("\n");
}

int main(void) {
  static long pairs[18][2];
  long n = sizeof(pairs) / sizeof(pairs[0]);
  for (long i = 0; i < n - 1; ++i)
    pairs[i][0] = i;
  pairs[n - 1][0] = 99;
  pairs[n - 1][1] = 7;
  status("status", syscall5(258, (long)pairs, n, 0, 0, 0));
  for (long i = 0; i < n; ++i) {
    put_hex((u64)pairs[i][0]);
    put(" ");
    put_hex((u64)pairs[i][1]);
    put("\n");
  }
  static unsigned long cpu0 = 1, cpu1 = 2;
  status("empty", syscall5(258, (long)pairs, 0, 0, 0, 0));
  status("cpu0", syscall5(258, (long)pairs, 1, sizeof(cpu0), (long)&cpu0, 0));
  status("cpu1", syscall5(258, (long)pairs, 1, sizeof(cpu1), (long)&cpu1, 0));
  status("nosize", syscall5(258, (long)pairs, 1, 0, (long)&cpu0, 0));
  status("noset", syscall5(258, (long)pairs, 1, sizeof(cpu0), 0, 0));
  status("nopairs", syscall5(258, 0, 1, 0, 0, 0));
  status("flags", syscall5(258, (long)pairs, n, 0, 0, 1));
  syscall5(64, 1, (long)buffer, used, 0, 0);
  return 0;
}
