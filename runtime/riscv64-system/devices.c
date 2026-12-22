//===- devices.c - Memory and devices of the RISC-V system runtime --------===//
//
// The physical memory of the machine: RAM, the CLINT, whose registers are
// state of the model, a 16550 serial port on the standard input and output of
// the host without an interrupt line, the test finisher of SiFive, which ends
// the run, and the tohost word of the test programs.
//
//===----------------------------------------------------------------------===//

#include "system.h"

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

static uint8_t *ram;
static uint64_t ram_size;

void ram_init(uint64_t size) {
  void *base = mmap(NULL, size, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (base == MAP_FAILED)
    fatal("cannot allocate %llu bytes of RAM", (unsigned long long)size);
  ram = base;
  ram_size = size;
}

void *ram_pointer(uint64_t address, uint64_t size) {
  uint64_t offset = address - RAM_BASE;
  if (offset >= ram_size || size > ram_size - offset)
    return NULL;
  return ram + offset;
}

// The registers of the CLINT for hart 0, at their offsets.
#define CLINT_MSIP 0
#define CLINT_MTIMECMP 0x4000
#define CLINT_MTIME 0xbff8

// Reads the register of the CLINT that holds an offset, a word of 4 or 8
// bytes at `base`.
static int clint_read(uint64_t offset, unsigned size, uint64_t *value) {
  uint64_t word, base;
  if (offset < CLINT_MSIP + 8) {
    word = (uint64_t)hart->msip;
    base = CLINT_MSIP;
  } else if (offset - CLINT_MTIMECMP < 8) {
    word = (uint64_t)hart->mtimecmp;
    base = CLINT_MTIMECMP;
  } else if (offset - CLINT_MTIME < 8) {
    word = (uint64_t)hart->mtime;
    base = CLINT_MTIME;
  } else {
    return 0;
  }
  if ((size != 4 && size != 8) || offset % size)
    return 0;
  word >>= (offset - base) * 8;
  *value = size == 8 ? word : (uint32_t)word;
  return 1;
}

static int clint_write(uint64_t offset, unsigned size, uint64_t value) {
  uint64_t old;
  if (!clint_read(offset & ~UINT64_C(7), 8, &old) ||
      (size != 4 && size != 8) || offset % size)
    return 0;
  uint64_t word = value;
  if (size == 4) {
    unsigned shift = (offset & 4) * 8;
    word = (old & ~(UINT64_C(0xffffffff) << shift)) |
           (uint64_t)(uint32_t)value << shift;
  }
  offset &= ~UINT64_C(7);
  if (offset == CLINT_MSIP)
    hart->msip = word & 1;
  else if (offset == CLINT_MTIMECMP)
    hart->mtimecmp = word;
  else
    hart->mtime = word;
  return 1;
}

// The registers of the serial port.
enum { UART_DATA, UART_IER, UART_IIR, UART_LCR, UART_MCR, UART_LSR, UART_MSR,
       UART_SCR };
#define UART_LCR_DLAB 0x80
#define UART_LSR_DATA 0x01
#define UART_LSR_IDLE 0x60
#define UART_IER_RECEIVED 0x01
#define UART_IER_EMPTY 0x02
#define UART_IIR_NONE 0x01
#define UART_IIR_EMPTY 0x02
#define UART_IIR_RECEIVED 0x04

static struct {
  uint8_t ier, lcr, mcr, scr, dll, dlm;
} uart;

// The character that starts a command to the simulator on a terminal, Ctrl-A.
#define ESCAPE 1

static int terminal, input_ended;
static struct termios terminal_mode;

// The characters that the serial port has received, in a ring.
static struct {
  unsigned char data[1 << 16];
  unsigned first, count;
} received;

static void console_restore(void) {
  tcsetattr(STDIN_FILENO, TCSANOW, &terminal_mode);
}

// Restores the terminal before a signal ends the run.
static void on_signal(int number) {
  console_restore();
  raise(number);
}

void console_init(void) {
  // A process in the background may not change the mode of its terminal.
  if (!isatty(STDIN_FILENO) || tcgetpgrp(STDIN_FILENO) != getpgrp() ||
      tcgetattr(STDIN_FILENO, &terminal_mode) != 0)
    return;
  terminal = 1;
  atexit(console_restore);
  struct sigaction action = {.sa_handler = on_signal,
                             .sa_flags = (int)SA_RESETHAND};
  static const int signals[] = {SIGHUP, SIGINT, SIGQUIT, SIGTERM};
  for (unsigned i = 0; i < sizeof signals / sizeof *signals; ++i)
    sigaction(signals[i], &action, NULL);
  struct termios raw = terminal_mode;
  raw.c_iflag &= ~(tcflag_t)(ICRNL | IXON);
  raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG | IEXTEN);
  tcsetattr(STDIN_FILENO, TCSANOW, &raw);
}

// Waits for input for at most a number of nanoseconds, and returns whether
// there is some.
static int input_ready(int64_t nanoseconds) {
  struct timespec limit = {.tv_sec = nanoseconds / 1000000000,
                           .tv_nsec = nanoseconds % 1000000000};
  fd_set inputs;
  FD_ZERO(&inputs);
  if (!input_ended)
    FD_SET(STDIN_FILENO, &inputs);
  return pselect(STDIN_FILENO + 1, &inputs, NULL, NULL, &limit, NULL) == 1;
}

// Takes the input that is ready. On a terminal, Ctrl-A x ends the run and
// Ctrl-A twice sends Ctrl-A, and characters that the ring has no space for are
// lost, so that a command is always seen.
static void take_input(void) {
  static int escaped;
  while ((terminal || received.count < sizeof received.data) &&
         input_ready(0)) {
    unsigned char c;
    if (read(STDIN_FILENO, &c, 1) != 1) {
      input_ended = 1;
      return;
    }
    if (terminal && !escaped && c == ESCAPE) {
      escaped = 1;
      continue;
    }
    if (escaped && c == 'x')
      exit(0);
    escaped = 0;
    if (received.count < sizeof received.data)
      received.data[(received.first + received.count++) %
                    sizeof received.data] = c;
  }
}

void console_poll(void) {
  if (terminal)
    take_input();
}

static int64_t now(void) {
  struct timespec time;
  clock_gettime(CLOCK_MONOTONIC, &time);
  return (int64_t)time.tv_sec * 1000000000 + time.tv_nsec;
}

// The most that the timer may be ahead of or behind the clock of the host
// before a wait takes them for equal, in nanoseconds.
#define MAX_DRIFT 100000000

void console_wait(uint64_t ticks, uint64_t time) {
  // The difference between the clock of the host and the timer.
  static uint64_t offset;
  if (!terminal)
    return;
  uint64_t tick = 1000000000 / TIMEBASE, begin = (uint64_t)now();
  int64_t whole = (int64_t)(ticks * tick);
  int64_t wait = (int64_t)(time * tick + offset - begin);
  if (wait < whole - MAX_DRIFT || wait > whole + MAX_DRIFT) {
    wait = whole;
    offset = begin + (uint64_t)whole - time * tick;
  }
  int64_t end = (int64_t)begin + wait;
  for (int64_t left; (left = end - now()) > 0;)
    if (input_ready(left))
      take_input();
}

static int uart_ready(void) {
  if (!received.count)
    take_input();
  return received.count != 0;
}

static uint8_t uart_read(uint64_t offset) {
  int dlab = uart.lcr & UART_LCR_DLAB;
  switch (offset) {
  case UART_DATA: {
    if (dlab)
      return uart.dll;
    if (!uart_ready())
      return 0;
    uint8_t c = received.data[received.first];
    received.first = (received.first + 1) % sizeof received.data;
    --received.count;
    return c;
  }
  case UART_IER:
    return dlab ? uart.dlm : uart.ier;
  case UART_IIR:
    if ((uart.ier & UART_IER_RECEIVED) && uart_ready())
      return UART_IIR_RECEIVED;
    return uart.ier & UART_IER_EMPTY ? UART_IIR_EMPTY : UART_IIR_NONE;
  case UART_LCR:
    return uart.lcr;
  case UART_MCR:
    return uart.mcr;
  case UART_LSR:
    return UART_LSR_IDLE | (uart_ready() ? UART_LSR_DATA : 0);
  case UART_SCR:
    return uart.scr;
  default:
    return 0;
  }
}

static void uart_write(uint64_t offset, uint8_t value) {
  int dlab = uart.lcr & UART_LCR_DLAB;
  switch (offset) {
  case UART_DATA:
    if (dlab) {
      uart.dll = value;
    } else {
      putchar(value);
      fflush(stdout);
    }
    break;
  case UART_IER:
    *(dlab ? &uart.dlm : &uart.ier) = value;
    break;
  case UART_LCR:
    uart.lcr = value;
    break;
  case UART_MCR:
    uart.mcr = value;
    break;
  case UART_SCR:
    uart.scr = value;
    break;
  }
}

// Ends the run when a program writes a command to the finisher: a success, a
// failure with a status in the high half, or a reset, which the machine does
// not support.
static void finisher_write(uint32_t value) {
  uint32_t command = value & 0xffff, status = value >> 16;
  if (command == 0x5555)
    exit(0);
  if (command == 0x3333)
    exit(status && status < 126 ? (int)status : 126);
  if (command == 0x7777)
    fatal("the program reset the machine");
}

static int contains(uint64_t base, uint64_t length, uint64_t address,
                    uint64_t size) {
  uint64_t offset = address - base;
  return offset < length && size <= length - offset;
}

int device_contains(uint64_t address, uint64_t size) {
  return contains(FINISHER_BASE, FINISHER_SIZE, address, size) ||
         contains(CLINT_BASE, CLINT_SIZE, address, size) ||
         contains(UART_BASE, UART_SIZE, address, size);
}

int device_read(uint64_t address, unsigned size, uint64_t *value) {
  if (address - CLINT_BASE < CLINT_SIZE)
    return clint_read(address - CLINT_BASE, size, value);
  if (address - UART_BASE < UART_SIZE && size == 1) {
    *value = uart_read(address - UART_BASE);
    return 1;
  }
  if (address == FINISHER_BASE && size == 4) {
    *value = 0;
    return 1;
  }
  return 0;
}

int device_write(uint64_t address, unsigned size, uint64_t value) {
  interrupts_changed = 1;
  if (address - CLINT_BASE < CLINT_SIZE)
    return clint_write(address - CLINT_BASE, size, value);
  if (address - UART_BASE < UART_SIZE && size == 1) {
    uart_write(address - UART_BASE, (uint8_t)value);
    return 1;
  }
  if (address == FINISHER_BASE && size == 4) {
    finisher_write((uint32_t)value);
    return 1;
  }
  return 0;
}

static uint64_t htif_tohost;

void htif_init(uint64_t address) { htif_tohost = address; }

void htif_written(uint64_t address, uint64_t size) {
  if (!htif_tohost || address >= htif_tohost + 8 ||
      address + size <= htif_tohost)
    return;
  uint64_t *tohost = ram_pointer(htif_tohost, 8);
  uint64_t command = *tohost;
  // The high 16 bits hold the device and its command. Device 1 is the
  // console, which accepts every command and whose command 1 writes a
  // character, and an odd value for device 0 ends the run with a status.
  if (command >> 56 == 1) {
    if (command >> 48 == 0x0101)
      putchar((unsigned char)command);
    *tohost = 0;
  } else if (command >> 48 == 0 && (command & 1)) {
    fflush(stdout);
    uint64_t status = command >> 1;
    if (status)
      fprintf(stderr, "isakit-system: the program failed with status %llu\n",
              (unsigned long long)status);
    exit(status == 0 ? 0 : status < 126 ? (int)status : 126);
  }
}
