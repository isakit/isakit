//===- devices.c - Devices of the AArch64 system runtime ------------------===//
//
// The PL011 serial port on the console, and the map of the devices. The port
// sends characters at once and receives them without a limit of its FIFO, so
// its transmit interrupt is pending whenever a program has written to it.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

// The registers of the serial port.
enum {
  UART_DR = 0x000,
  UART_FR = 0x018,
  UART_IBRD = 0x024,
  UART_FBRD = 0x028,
  UART_LCR_H = 0x02c,
  UART_CR = 0x030,
  UART_IFLS = 0x034,
  UART_IMSC = 0x038,
  UART_RIS = 0x03c,
  UART_MIS = 0x040,
  UART_ICR = 0x044,
  UART_ID = 0xfe0,
};

#define FR_RX_EMPTY 0x10
#define FR_TX_EMPTY 0x80
#define INT_RECEIVE 0x10
#define INT_TRANSMIT 0x20
#define INT_TIMEOUT 0x40

static struct {
  uint32_t ibrd, fbrd, lcr_h, cr, ifls, imsc, ris;
} uart = {.cr = 0x300, .ifls = 0x12};

// Updates the receive interrupts, which are pending while there is input.
static void update(void) {
  uint32_t receive = INT_RECEIVE | INT_TIMEOUT;
  uart.ris = (uart.ris & ~receive) | (console_available() ? receive : 0);
  gic_set_line(INTID_UART, (uart.ris & uart.imsc) != 0);
}

void uart_poll(void) {
  console_poll();
  update();
}

static uint32_t uart_read(unsigned offset) {
  switch (offset) {
  case UART_DR: {
    uint32_t c = console_available() ? console_read() : 0;
    update();
    return c;
  }
  case UART_FR:
    return FR_TX_EMPTY | (console_available() ? 0 : FR_RX_EMPTY);
  case UART_IBRD:
    return uart.ibrd;
  case UART_FBRD:
    return uart.fbrd;
  case UART_LCR_H:
    return uart.lcr_h;
  case UART_CR:
    return uart.cr;
  case UART_IFLS:
    return uart.ifls;
  case UART_IMSC:
    return uart.imsc;
  case UART_RIS:
    return uart.ris;
  case UART_MIS:
    return uart.ris & uart.imsc;
  }
  // The identification of a PL011, and of a PrimeCell.
  static const uint8_t id[] = {0x11, 0x10, 0x14, 0x00, 0x0d, 0xf0, 0x05, 0xb1};
  if (offset >= UART_ID)
    return id[(offset - UART_ID) / 4];
  return 0;
}

static void uart_write(unsigned offset, uint32_t value) {
  switch (offset) {
  case UART_DR:
    console_write((uint8_t)value);
    uart.ris |= INT_TRANSMIT;
    break;
  case UART_IBRD:
    uart.ibrd = value & 0xffff;
    break;
  case UART_FBRD:
    uart.fbrd = value & 0x3f;
    break;
  case UART_LCR_H:
    uart.lcr_h = value & 0xff;
    break;
  case UART_CR:
    uart.cr = value & 0xffff;
    break;
  case UART_IFLS:
    uart.ifls = value & 0x3f;
    break;
  case UART_IMSC:
    uart.imsc = value & 0x7ff;
    break;
  case UART_ICR:
    uart.ris &= ~value;
    break;
  }
  update();
}

int device_read(uint64_t address, unsigned size, uint64_t *value) {
  if (address - GICD_BASE < GICD_SIZE || address - GICR_BASE < GICR_SIZE)
    return gic_read(address, size, value);
  // The registers of the port are words, whose lower part an access may read.
  if (address - UART_BASE < UART_SIZE && address % 4 == 0 && size <= 4) {
    uint32_t word = uart_read((unsigned)(address - UART_BASE));
    *value = size == 4 ? word : word & ((UINT32_C(1) << size * 8) - 1);
    return 1;
  }
  return 0;
}

int device_write(uint64_t address, unsigned size, uint64_t value) {
  interrupts_changed = 1;
  if (address - GICD_BASE < GICD_SIZE || address - GICR_BASE < GICR_SIZE)
    return gic_write(address, size, value);
  if (address - UART_BASE < UART_SIZE && address % 4 == 0 && size <= 4) {
    uart_write((unsigned)(address - UART_BASE), (uint32_t)value);
    return 1;
  }
  return 0;
}
