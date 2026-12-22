//===- cpu.h - x86-64 system mode of the C runtime --------------*- C -*-===//
//
// Declarations shared by the x86-64 parts of the system-mode runtime, which run
// a model of spec/x86_64/system-roots.yaml with the timer, the interrupt
// controllers, and the serial port of a PC, which has no APIC.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_CPU_H
#define ISAKIT_CPU_H

#include "../system/system.h"

#include <stdbool.h>

// The frequency of the time-stamp counter, which is also the unit of time of
// the devices.
#define TIMEBASE UINT64_C(1000000000)

extern struct isakit_state *cpu;

// The time since the start, in ticks of TIMEBASE. Each step takes one.
extern uint64_t now;

// The difference between the time-stamp counter and `now`.
extern uint64_t tsc_offset;

// Whether the processor has halted until an interrupt.
extern bool halted;

// An exception, with the address of a page fault.
struct event {
  unsigned vector;
  uint32_t error_code;
  uint64_t address;
};

// The exception that the last root or translation ended with.
extern struct event event;

// Takes the exception of the outcome of a root into `event`, or returns false
// when the root retired.
bool take_event(isakit_outcome outcome);

// Abandons the current instruction or delivery and takes `event`.
_Noreturn void raise_event(void);

//===----------------------------------------------------------------------===//
// Memory
//===----------------------------------------------------------------------===//

// The kind of an access, and whose permissions it has.
enum kind { FETCH, LOAD, STORE, KINDS };
enum { AS_SUPERVISOR = 0, AS_USER = 1, IMPLICIT = 2 };

// Returns 15 bytes at the address of an instruction, whose bytes on a page that
// has no translation read as zero, or null with the exception in `event`.
const uint8_t *fetch(struct isakit_state *s, uint64_t address);
// Accesses the memory at a linear address, or raises the exception of the
// access. An access that raises one has no effect.
void load(struct isakit_state *s, void *to, uint64_t address, unsigned size,
          enum kind kind, unsigned mode);
void store(struct isakit_state *s, const void *from, uint64_t address,
           unsigned size, unsigned mode);
// Raises the exception of an access when it has one.
void check_access(struct isakit_state *s, uint64_t address, unsigned size,
                  enum kind kind, unsigned mode);

// Reads an entry of a paging structure.
uint64_t read_entry(uint64_t address);

// Discards the cached translations, those of global pages only when `global`
// is set, or those of one address.
void tlb_flush(bool global);
void tlb_flush_page(uint64_t address);
// Discards the cached translations when a register that they depend on has
// changed.
void tlb_check(struct isakit_state *s);

//===----------------------------------------------------------------------===//
// Devices
//===----------------------------------------------------------------------===//

// Reads or writes an I/O port. A port that no device has reads as ones.
uint8_t port_read(uint16_t port);
void port_write(uint16_t port, uint8_t value);

// The time at which devices_advance has something to do.
extern uint64_t next_event;
// Brings the devices to the current time, and takes the input of the console
// from time to time.
void devices_advance(void);
// Takes the input of the console into the serial port.
void serial_poll(void);

// Whether the interrupt controllers request an interrupt, and its vector, whose
// request ends.
extern bool interrupt_requested;
unsigned interrupt_acknowledge(void);

// Sets the level of the line of an interrupt.
void pic_set_line(unsigned line, bool level);
uint8_t pic_read(uint16_t port);
void pic_write(uint16_t port, uint8_t value);

uint8_t pit_read(uint16_t port);
void pit_write(uint16_t port, uint8_t value);
// Sends the interrupt of the timer when it is due, and returns the time of the
// next one, or UINT64_MAX.
uint64_t pit_advance(void);
// The output of the timer of the speaker, and the gate that starts it.
bool pit_speaker(void);
void pit_set_gate(bool gate);

#endif // ISAKIT_CPU_H
