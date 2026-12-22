//===- system.h - RISC-V system mode of the C runtime -----------*- C -*-===//
//
// Declarations shared by the parts of the system-mode runtime, which runs a
// bare-metal RV64 program on a model of spec/riscv/system-roots.yaml with
// physical memory, a timer, and a serial port.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_SYSTEM_H
#define ISAKIT_SYSTEM_H

// The runtime uses the POSIX interfaces of the host C library.
#define _GNU_SOURCE

#include "model.h"

#include <stddef.h>
#include <stdint.h>

// The physical memory map. The CLINT is where spec/riscv/hart.yaml has it.
#define FINISHER_BASE UINT64_C(0x100000)
#define FINISHER_SIZE UINT64_C(0x1000)
#define CLINT_BASE UINT64_C(0x2000000)
#define CLINT_SIZE UINT64_C(0xc000)
#define UART_BASE UINT64_C(0x10000000)
#define UART_SIZE UINT64_C(0x100)
#define RAM_BASE UINT64_C(0x80000000)

#define PAGE_SIZE UINT64_C(4096)

// The frequency of the timer, in ticks per second.
#define TIMEBASE UINT64_C(10000000)

// The exception codes that the runtime raises or inspects.
#define CAUSE_FETCH_ACCESS_FAULT 1
#define CAUSE_ILLEGAL_INSTRUCTION 2
#define CAUSE_FETCH_PAGE_FAULT 12

extern struct isakit_state *hart;

// The trap that the last root ended with through the isakit_trap cut, with
// its exception code and trap value.
struct trap {
  unsigned cause;
  uint64_t value;
};

extern struct trap last_trap;

// Whether the hart must look for an interrupt to take before the next
// instruction, because the state that interrupts depend on may have changed.
extern int interrupts_changed;

_Noreturn void fatal(const char *format, ...);

// Reserves the RAM of the machine, which reads as zero.
void ram_init(uint64_t size);
// Returns the host address of a range of RAM, or null when some byte of the
// range is outside the RAM.
void *ram_pointer(uint64_t address, uint64_t size);

// Returns whether a range of addresses is within one device.
int device_contains(uint64_t address, uint64_t size);
// Reads or writes a device register of 1, 2, 4, or 8 bytes. Each returns
// whether a device has the register.
int device_read(uint64_t address, unsigned size, uint64_t *value);
int device_write(uint64_t address, unsigned size, uint64_t value);

// Prepares the console, and restores a terminal when the run ends.
void console_init(void);
// Takes the input of a terminal, which may hold a command to the simulator.
void console_poll(void);
// Sleeps for a wait of a number of ticks that ends at a time of the timer,
// when the console is a terminal, so that the timer follows the clock of the
// host.
void console_wait(uint64_t ticks, uint64_t time);

// Sets the physical address of the tohost word of the program, through which
// it writes characters and ends the run.
void htif_init(uint64_t address);
// Serves a command after a write to a range of RAM.
void htif_written(uint64_t address, uint64_t size);

// Returns the host address of an instruction halfword, or null with the
// exception of the fetch in last_trap.
const void *fetch_pointer(struct isakit_state *s, uint64_t address);
// Discards the cached translations.
void tlb_flush(void);
// Discards the cached translations when a CSR they depend on has changed.
void tlb_check(struct isakit_state *s);

#endif // ISAKIT_SYSTEM_H
