//===- serial.c - 16550 serial port of the system runtime -----------------===//
//
// The port sends characters at once, so that its transmitter is always empty,
// and receives them without a limit of its FIFO.
//
//===----------------------------------------------------------------------===//

#include "system.h"

#include "serial.h"

enum { DATA, IER, IIR, LCR, MCR, LSR, MSR, SCR };

#define IER_RECEIVED 0x01
#define IER_EMPTY 0x02
#define IIR_NONE 0x01
#define IIR_EMPTY 0x02
#define IIR_RECEIVED 0x04
#define IIR_FIFO 0xc0
#define FCR_ENABLE 0x01
#define LCR_DLAB 0x80
#define LSR_DATA 0x01
#define LSR_IDLE 0x60

static struct {
  uint8_t ier, fcr, lcr, mcr, scr, dll, dlm;
  // Whether the empty transmitter has an interrupt that no read of IIR has
  // reported.
  int empty;
} port;

static int ready(void) {
  if (!console_available())
    console_poll();
  return console_available() != 0;
}

static uint8_t interrupt_id(void) {
  if ((port.ier & IER_RECEIVED) && console_available())
    return IIR_RECEIVED;
  return (port.ier & IER_EMPTY) && port.empty ? IIR_EMPTY : IIR_NONE;
}

int serial_interrupt(void) { return interrupt_id() != IIR_NONE; }

uint8_t serial_read(unsigned offset) {
  int dlab = port.lcr & LCR_DLAB;
  switch (offset) {
  case DATA:
    if (dlab)
      return port.dll;
    return ready() ? console_read() : 0;
  case IER:
    return dlab ? port.dlm : port.ier;
  case IIR: {
    ready();
    uint8_t id = interrupt_id();
    if (id == IIR_EMPTY)
      port.empty = 0;
    return id | (port.fcr & FCR_ENABLE ? IIR_FIFO : 0);
  }
  case LCR:
    return port.lcr;
  case MCR:
    return port.mcr;
  case LSR:
    return LSR_IDLE | (ready() ? LSR_DATA : 0);
  case SCR:
    return port.scr;
  default:
    return 0;
  }
}

void serial_write(unsigned offset, uint8_t value) {
  int dlab = port.lcr & LCR_DLAB;
  switch (offset) {
  case DATA:
    if (dlab) {
      port.dll = value;
    } else {
      console_write(value);
      port.empty = 1;
    }
    break;
  case IER:
    if (dlab) {
      port.dlm = value;
    } else {
      // An empty transmitter interrupts when its interrupt becomes enabled.
      if (value & ~port.ier & IER_EMPTY)
        port.empty = 1;
      port.ier = value & 0x0f;
    }
    break;
  case IIR:
    port.fcr = value;
    break;
  case LCR:
    port.lcr = value;
    break;
  case MCR:
    port.mcr = value & 0x1f;
    break;
  case SCR:
    port.scr = value;
    break;
  }
}
