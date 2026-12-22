//===- devices.c - Devices of the x86-64 system runtime -------------------===//
//
// The I/O ports of the machine: the interrupt controllers, the timer, a
// real-time clock without interrupts, which starts in 1970, a serial port, the
// reset line of the keyboard controller, and a port that ends the run with the
// status that a program writes.
//
//===----------------------------------------------------------------------===//

#include "cpu.h"

#include "../system/serial.h"

#include <stdlib.h>
#include <time.h>

#define PORT_PIC 0x20
#define PORT_PIC2 0xa0
#define PORT_PIT 0x40
#define PORT_SYSTEM 0x61
#define PORT_KEYBOARD 0x64
#define PORT_CLOCK 0x70
#define PORT_CLOCK_DATA 0x71
#define PORT_EXIT 0xf4
#define PORT_SERIAL 0x3f8

#define SERIAL_LINE 4
#define KEYBOARD_RESET 0xfe

// The bits of the system port.
#define SYSTEM_GATE 0x01
#define SYSTEM_REFRESH 0x10
#define SYSTEM_SPEAKER 0x20

// The time between looks at the input of the console.
#define POLL_INTERVAL 100000

// The time of an update of the clock.
#define UPDATE_TIME 2000000

uint64_t next_event;
static uint64_t next_poll;
static uint8_t system_port, clock_register;

static uint8_t to_bcd(int value) {
  return (uint8_t)(value / 10 << 4 | value % 10);
}

// Reads a register of the clock, which counts hours to 24 in decimal digits.
static uint8_t clock_read(void) {
  time_t seconds = (time_t)(now / TIMEBASE);
  struct tm t;
  gmtime_r(&seconds, &t);
  switch (clock_register) {
  case 0x00:
    return to_bcd(t.tm_sec);
  case 0x02:
    return to_bcd(t.tm_min);
  case 0x04:
    return to_bcd(t.tm_hour);
  case 0x06:
    return to_bcd(t.tm_wday + 1);
  case 0x07:
    return to_bcd(t.tm_mday);
  case 0x08:
    return to_bcd(t.tm_mon + 1);
  case 0x09:
    return to_bcd(t.tm_year % 100);
  case 0x0a:
    // The bit of an update in progress is set before the second changes.
    return now % TIMEBASE >= TIMEBASE - UPDATE_TIME ? 0xa6 : 0x26;
  case 0x0b:
    return 0x02;
  case 0x0d:
    return 0x80;
  default:
    return 0;
  }
}

static void update_serial(void) {
  pic_set_line(SERIAL_LINE, serial_interrupt());
}

void serial_poll(void) {
  console_poll();
  update_serial();
}

void devices_advance(void) {
  if (now >= next_poll) {
    next_poll = now + POLL_INTERVAL;
    serial_poll();
  }
  next_event = pit_advance();
  if (next_poll < next_event)
    next_event = next_poll;
}

uint8_t port_read(uint16_t port) {
  if ((port & ~1) == PORT_PIC || (port & ~1) == PORT_PIC2)
    return pic_read(port);
  if ((port & ~3) == PORT_PIT)
    return pit_read(port);
  if ((port & ~(SERIAL_SIZE - 1)) == PORT_SERIAL) {
    uint8_t value = serial_read(port % SERIAL_SIZE);
    update_serial();
    return value;
  }
  switch (port) {
  case PORT_SYSTEM:
    // The refresh of the memory toggles its bit about every 15 microseconds.
    return system_port | (now / 15000 % 2 ? SYSTEM_REFRESH : 0) |
           (pit_speaker() ? SYSTEM_SPEAKER : 0);
  case PORT_KEYBOARD:
    return 0;
  case PORT_CLOCK_DATA:
    return clock_read();
  default:
    return 0xff;
  }
}

void port_write(uint16_t port, uint8_t value) {
  if ((port & ~1) == PORT_PIC || (port & ~1) == PORT_PIC2) {
    pic_write(port, value);
  } else if ((port & ~3) == PORT_PIT) {
    pit_write(port, value);
    devices_advance();
  } else if ((port & ~(SERIAL_SIZE - 1)) == PORT_SERIAL) {
    serial_write(port % SERIAL_SIZE, value);
    update_serial();
  } else if (port == PORT_SYSTEM) {
    system_port = value & 3;
    pit_set_gate(value & SYSTEM_GATE);
  } else if (port == PORT_CLOCK) {
    clock_register = value & 0x7f;
  } else if (port == PORT_KEYBOARD && value == KEYBOARD_RESET) {
    fatal("the program reset the machine");
  } else if (port == PORT_EXIT) {
    exit(value);
  }
}
