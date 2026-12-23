//===- devices.c - Devices of the AArch64 system runtime ------------------===//
//
// The PL011 serial port on the console, and the map of the devices. The port
// sends characters at once and receives them without a limit of its FIFO, so
// its transmit interrupt is pending whenever a program has written to it. The
// Secure state has another port, which only sends, and a PL061 GPIO controller,
// whose first two lines power the machine off and reset it.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#include <stdlib.h>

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

static struct uart {
  uint32_t ibrd, fbrd, lcr_h, cr, ifls, imsc, ris;
  unsigned intid;
  bool receives;
} uarts[] = {{.cr = 0x300, .ifls = 0x12, .intid = INTID_UART, .receives = true},
             {.cr = 0x300, .ifls = 0x12, .intid = INTID_SECURE_UART}};

static bool has_input(const struct uart *uart) {
  return uart->receives && console_available();
}

// Updates the receive interrupts, which are pending while there is input.
static void update(struct uart *uart) {
  uint32_t receive = INT_RECEIVE | INT_TIMEOUT;
  uart->ris = (uart->ris & ~receive) | (has_input(uart) ? receive : 0);
  gic_set_line(uart->intid, (uart->ris & uart->imsc) != 0);
}

void uart_poll(void) {
  console_poll();
  update(&uarts[0]);
}

static uint32_t uart_read(struct uart *uart, unsigned offset) {
  switch (offset) {
  case UART_DR: {
    uint32_t c = has_input(uart) ? console_read() : 0;
    update(uart);
    return c;
  }
  case UART_FR:
    return FR_TX_EMPTY | (has_input(uart) ? 0 : FR_RX_EMPTY);
  case UART_IBRD:
    return uart->ibrd;
  case UART_FBRD:
    return uart->fbrd;
  case UART_LCR_H:
    return uart->lcr_h;
  case UART_CR:
    return uart->cr;
  case UART_IFLS:
    return uart->ifls;
  case UART_IMSC:
    return uart->imsc;
  case UART_RIS:
    return uart->ris;
  case UART_MIS:
    return uart->ris & uart->imsc;
  }
  // The identification of a PL011, and of a PrimeCell.
  static const uint8_t id[] = {0x11, 0x10, 0x14, 0x00, 0x0d, 0xf0, 0x05, 0xb1};
  if (offset >= UART_ID)
    return id[(offset - UART_ID) / 4];
  return 0;
}

static void uart_write(struct uart *uart, unsigned offset, uint32_t value) {
  switch (offset) {
  case UART_DR:
    console_write((uint8_t)value);
    uart->ris |= INT_TRANSMIT;
    break;
  case UART_IBRD:
    uart->ibrd = value & 0xffff;
    break;
  case UART_FBRD:
    uart->fbrd = value & 0x3f;
    break;
  case UART_LCR_H:
    uart->lcr_h = value & 0xff;
    break;
  case UART_CR:
    uart->cr = value & 0xffff;
    break;
  case UART_IFLS:
    uart->ifls = value & 0x3f;
    break;
  case UART_IMSC:
    uart->imsc = value & 0x7ff;
    break;
  case UART_ICR:
    uart->ris &= ~value;
    break;
  }
  update(uart);
}

// Returns the serial port that an access reaches, or null.
static struct uart *uart_at(uint64_t address, unsigned size, bool secure) {
  // The registers are words, whose lower part an access may read.
  if (address % 4 || size > 4)
    return NULL;
  if (address - UART_BASE < UART_SIZE)
    return &uarts[0];
  return secure && address - SECURE_UART_BASE < UART_SIZE ? &uarts[1] : NULL;
}

// The data registers of the GPIO controller, whose address selects the lines
// that an access reaches, and the direction of the lines.
#define GPIO_DATA_SIZE 0x400
#define GPIO_DIRECTION 0x400
#define GPIO_POWER_OFF 1
#define GPIO_RESET 2

static uint32_t gpio_data, gpio_direction;

static bool is_gpio(uint64_t address, bool secure) {
  return secure && address - SECURE_GPIO_BASE < SECURE_GPIO_SIZE;
}

static uint32_t gpio_read(unsigned offset) {
  if (offset < GPIO_DATA_SIZE)
    return gpio_data & offset >> 2;
  return offset == GPIO_DIRECTION ? gpio_direction : 0;
}

static void gpio_write(unsigned offset, uint32_t value) {
  // A write only reaches the lines that are outputs.
  uint32_t lines = offset >> 2 & gpio_direction;
  if (offset < GPIO_DATA_SIZE)
    gpio_data = (gpio_data & ~lines) | (value & lines);
  else if (offset == GPIO_DIRECTION)
    gpio_direction = value & 0xff;
  if (gpio_data & GPIO_POWER_OFF)
    exit(0);
  if (gpio_data & GPIO_RESET)
    fatal("the program reset the machine");
}

int device_read(uint64_t address, unsigned size, bool secure, uint64_t *value) {
  if (address - GICD_BASE < GICD_SIZE || address - GICR_BASE < GICR_SIZE)
    return gic_read(address, size, secure, value);
  struct uart *uart = uart_at(address, size, secure);
  uint32_t word;
  if (uart)
    word = uart_read(uart, (unsigned)(address % UART_SIZE));
  else if (is_gpio(address, secure))
    word = gpio_read((unsigned)(address - SECURE_GPIO_BASE));
  else
    return 0;
  *value = size >= 4 ? word : word & ((UINT32_C(1) << size * 8) - 1);
  return 1;
}

int device_write(uint64_t address, unsigned size, bool secure, uint64_t value) {
  interrupts_changed = 1;
  if (address - GICD_BASE < GICD_SIZE || address - GICR_BASE < GICR_SIZE)
    return gic_write(address, size, secure, value);
  struct uart *uart = uart_at(address, size, secure);
  if (uart)
    uart_write(uart, (unsigned)(address % UART_SIZE), (uint32_t)value);
  else if (is_gpio(address, secure))
    gpio_write((unsigned)(address - SECURE_GPIO_BASE), (uint32_t)value);
  else
    return 0;
  return 1;
}
