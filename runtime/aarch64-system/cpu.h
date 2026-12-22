//===- cpu.h - AArch64 system mode of the C runtime -------------*- C -*-===//
//
// Declarations shared by the AArch64 parts of the system-mode runtime, which
// run a model of spec/aarch64/system-roots.yaml with a GICv3, the generic
// timer, and a PL011 serial port. The memory map is that of the virt machine
// of QEMU.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_CPU_H
#define ISAKIT_CPU_H

#include "../system/system.h"

#define GICD_BASE UINT64_C(0x08000000)
#define GICD_SIZE UINT64_C(0x10000)
#define GICR_BASE UINT64_C(0x080a0000)
#define GICR_SIZE UINT64_C(0x20000)
#define UART_BASE UINT64_C(0x09000000)
#define UART_SIZE UINT64_C(0x1000)
#define RAM_BASE UINT64_C(0x40000000)

// The frequency of the timer, in ticks per second.
#define TIMEBASE UINT64_C(10000000)

// The interrupts of the devices.
#define INTID_VIRTUAL_TIMER 27
#define INTID_PHYSICAL_TIMER 30
#define INTID_UART 33

extern struct isakit_state *cpu;

// The instruction that the processor is running.
extern uint32_t current_instruction;

// The exception that the last root took through the AArch64_TakeException cut,
// as the arguments of the root that takes it.
extern struct isakit_root_take_exception_args exception;

// Abandons the current instruction and takes `exception`.
_Noreturn void raise_exception(void);

// Whether the processor must look for an interrupt to take before the next
// instruction, because the state that interrupts depend on may have changed.
extern int interrupts_changed;

// The effects of the current instruction that the processor has to follow.
extern int branch_taken, wait_requested;

//===----------------------------------------------------------------------===//
// Memory
//===----------------------------------------------------------------------===//

// The properties of an access that its translation depends on.
struct access {
  // The Exception level whose permissions apply.
  unsigned el;
  int exclusive;
  // Whether the access has acquire or release semantics.
  int ordered;
  // Whether the access is aligned to the size of its elements.
  int aligned;
};

// Returns the instruction at an address, or raises the exception of the fetch.
uint32_t fetch(struct isakit_state *s, uint64_t address);
// Accesses the memory at a virtual address, or raises the exception of the
// access. An access that raises one has no effect.
void load(struct isakit_state *s, void *to, uint64_t address, unsigned size,
          struct access access);
void store(struct isakit_state *s, const void *from, uint64_t address,
           unsigned size, struct access access);
// Return the host address of the memory of an atomic access, and of a block
// that DC ZVA zeroes, whose operand is `operand`.
void *atomic_pointer(struct isakit_state *s, uint64_t address,
                     struct access access);
void *zero_pointer(struct isakit_state *s, uint64_t operand, uint64_t address,
                   struct access access);
// Raises the exception of a store when it has one.
void check_store(struct isakit_state *s, uint64_t address, unsigned size,
                 struct access access);

// Clears the exclusive monitor.
void monitor_clear(void);

// Whether the last descriptor of a translation table that the model read is
// that of a block.
extern int walk_found_block;

// Discards the cached translations, or those of one address.
void tlb_flush(void);
void tlb_flush_page(uint64_t address);
// Discards the cached translations that a changed register affects.
void tlb_check(struct isakit_state *s);

//===----------------------------------------------------------------------===//
// Devices
//===----------------------------------------------------------------------===//

// Reads or writes a device register of 1, 2, 4, or 8 bytes. Each returns
// whether a device has the register.
int device_read(uint64_t address, unsigned size, uint64_t *value);
int device_write(uint64_t address, unsigned size, uint64_t value);

// Takes the input of the console into the serial port.
void uart_poll(void);

void gic_init(void);
int gic_read(uint64_t address, unsigned size, uint64_t *value);
int gic_write(uint64_t address, unsigned size, uint64_t value);
// Sets the level of the line of an interrupt.
void gic_set_line(unsigned intid, int level);

// The interrupt that the GIC signals to the processor.
enum signal { SIGNAL_NONE, SIGNAL_IRQ, SIGNAL_FIQ };
enum signal gic_signal(void);

#endif // ISAKIT_CPU_H
