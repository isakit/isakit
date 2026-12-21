//===- devices.c - Memory and devices of the RISC-V system runtime --------===//
//
// The physical memory of the machine: RAM, the CLINT, whose registers are
// state of the model, a 16550 serial port on the standard input and output of
// the host without an interrupt line, and the tohost word of the test programs.
//
//===----------------------------------------------------------------------===//

#include "system.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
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
  int received;
} uart = {.received = -1};

// Takes a character from the standard input when one is ready.
static int uart_ready(void) {
  if (uart.received >= 0)
    return 1;
  struct pollfd input = {.fd = STDIN_FILENO, .events = POLLIN};
  unsigned char c;
  if (poll(&input, 1, 0) != 1 || read(STDIN_FILENO, &c, 1) != 1)
    return 0;
  uart.received = c;
  return 1;
}

static uint8_t uart_read(uint64_t offset) {
  int dlab = uart.lcr & UART_LCR_DLAB;
  switch (offset) {
  case UART_DATA: {
    if (dlab)
      return uart.dll;
    uint8_t c = uart_ready() ? (uint8_t)uart.received : 0;
    uart.received = -1;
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

static int contains(uint64_t base, uint64_t length, uint64_t address,
                    uint64_t size) {
  uint64_t offset = address - base;
  return offset < length && size <= length - offset;
}

int device_contains(uint64_t address, uint64_t size) {
  return contains(CLINT_BASE, CLINT_SIZE, address, size) ||
         contains(UART_BASE, UART_SIZE, address, size);
}

int device_read(uint64_t address, unsigned size, uint64_t *value) {
  if (address - CLINT_BASE < CLINT_SIZE)
    return clint_read(address - CLINT_BASE, size, value);
  if (address - UART_BASE < UART_SIZE && size == 1) {
    *value = uart_read(address - UART_BASE);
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
