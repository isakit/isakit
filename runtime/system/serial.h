//===- serial.h - 16550 serial port of the system runtime -------*- C -*-===//
//
// A 16550 serial port on the console, for the machines that have one.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SERIAL_H
#define ISAKIT_SERIAL_H

#include <stdint.h>

// The number of registers, each a byte.
#define SERIAL_SIZE 8

uint8_t serial_read(unsigned offset);
void serial_write(unsigned offset, uint8_t value);
// Whether the port requests an interrupt.
int serial_interrupt(void);

#endif // ISAKIT_SERIAL_H
