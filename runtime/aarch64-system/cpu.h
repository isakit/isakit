//===- cpu.h - AArch64 system mode of the C runtime -------------*- C -*-===//
//
// Declarations shared by the AArch64 parts of the system-mode runtime, which
// run a model of spec/aarch64/system-roots.yaml with a GICv3, the generic
// timer, and a PL011 serial port. With EL3, the machine also has memory, a
// serial port, and a GPIO controller of the Secure state. The memory map is
// that of the virt machine of QEMU.
//
//===----------------------------------------------------------------------===//

#ifndef ISAKIT_CPU_H
#define ISAKIT_CPU_H

#include "../system/system.h"

#include <stdbool.h>

#define GICD_BASE UINT64_C(0x08000000)
#define GICD_SIZE UINT64_C(0x10000)
#define GICR_BASE UINT64_C(0x080a0000)
#define GICR_SIZE UINT64_C(0x20000)
#define UART_BASE UINT64_C(0x09000000)
#define UART_SIZE UINT64_C(0x1000)
#define SECURE_UART_BASE UINT64_C(0x09040000)
#define SECURE_GPIO_BASE UINT64_C(0x090b0000)
#define SECURE_GPIO_SIZE UINT64_C(0x1000)
#define SECURE_FLASH_BASE UINT64_C(0)
#define SECURE_FLASH_SIZE UINT64_C(0x04000000)
#define SECURE_RAM_BASE UINT64_C(0x0e000000)
#define SECURE_RAM_SIZE UINT64_C(0x01000000)
#define RAM_BASE UINT64_C(0x40000000)

// The frequency of the timer, in ticks per second.
#define TIMEBASE UINT64_C(10000000)

// Whether the model has EL2, as spec/aarch64/system-el2.yaml does.
#ifdef ISAKIT_STATE_HCR_EL2
#define HAVE_EL2 1

// The bits of HCR_EL2 that route interrupts and make virtual ones pending.
#define HCR_FMO (UINT64_C(1) << 3)
#define HCR_IMO (UINT64_C(1) << 4)
#define HCR_AMO (UINT64_C(1) << 5)
#define HCR_VF (UINT64_C(1) << 6)
#define HCR_VI (UINT64_C(1) << 7)
#define HCR_VSE (UINT64_C(1) << 8)
#define HCR_TGE (UINT64_C(1) << 27)
#endif

// Whether the model has EL3 and the Secure state, as
// spec/aarch64/system-el3.yaml does.
#ifdef ISAKIT_STATE_SCR_EL3
#define HAVE_EL3 1

#define SCR_NS (UINT64_C(1) << 0)
#define SCR_IRQ (UINT64_C(1) << 1)
#define SCR_FIQ (UINT64_C(1) << 2)
#endif

// Whether the model has the ICH registers of the virtual CPU interface of the
// GIC.
#if defined(ISAKIT_STATE_ICH_HCR_EL2) && defined(ISAKIT_STATE_ICH_VMCR_EL2) && \
    defined(ISAKIT_STATE_ICH_LR_EL2) && defined(ISAKIT_STATE_ICH_AP0R_EL2) &&  \
    defined(ISAKIT_STATE_ICH_AP1R_EL2)
#define HAVE_VGIC 1
#endif

// The interrupts of the devices.
#define INTID_MAINTENANCE 25
#define INTID_HYPERVISOR_TIMER 26
#define INTID_VIRTUAL_TIMER 27
#define INTID_SECURE_TIMER 29
#define INTID_PHYSICAL_TIMER 30
#define INTID_UART 33
#define INTID_SECURE_UART 40

extern struct isakit_state *cpu;

// The Security state of the Exception levels below EL3, and of the processor.
static inline bool lower_is_secure(void) {
#ifdef HAVE_EL3
  return !(cpu->SCR_EL3 & SCR_NS);
#else
  return false;
#endif
}

static inline bool is_secure(void) {
  return cpu->PSTATE.EL == 3 || lower_is_secure();
}

// Whether the processor has EL2 in the Security state below EL3.
static inline bool el2_enabled(void) {
#ifdef HAVE_EL2
  return !lower_is_secure();
#else
  return false;
#endif
}

// The instruction that the processor is running.
extern uint32_t current_instruction;

// The exception that the last root took through the AArch64_TakeException cut,
// as the arguments of the root that takes it to EL1, and the level that takes
// it.
extern struct isakit_root_take_exception_args exception;
extern unsigned exception_level;

// Whether an interrupt that ends a WFI is pending.
int interrupt_pending(void);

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
// Returns the host address of a range of physical memory, or null when an
// access of a Security state does not reach memory there.
void *memory_pointer(uint64_t address, uint64_t size, bool secure);
// Raises the exception of a store when it has one.
void check_store(struct isakit_state *s, uint64_t address, unsigned size,
                 struct access access);

// Clears the exclusive monitor.
void monitor_clear(void);

// Whether the model has read the descriptor of a block since the last
// translation.
extern int walk_found_block;

// Discards the cached translations, or those of one address.
void tlb_flush(void);
void tlb_flush_page(uint64_t address);
// Discards the cached translations that a changed register affects.
void tlb_check(struct isakit_state *s);

//===----------------------------------------------------------------------===//
// Devices
//===----------------------------------------------------------------------===//

// Reads or writes a device register of 1, 2, 4, or 8 bytes with an access of a
// Security state. Each returns whether a device has the register.
int device_read(uint64_t address, unsigned size, bool secure, uint64_t *value);
int device_write(uint64_t address, unsigned size, bool secure, uint64_t value);

// Takes the input of the console into the serial port.
void uart_poll(void);

void gic_init(void);
int gic_read(uint64_t address, unsigned size, bool secure, uint64_t *value);
int gic_write(uint64_t address, unsigned size, bool secure, uint64_t value);
// Sets the level of the line of an interrupt.
void gic_set_line(unsigned intid, int level);

// The interrupt that the GIC signals to the processor.
enum signal { SIGNAL_NONE, SIGNAL_IRQ, SIGNAL_FIQ };
enum signal gic_signal(void);
// Ends the activity of an interrupt.
void gic_deactivate(unsigned intid);

#ifdef HAVE_VGIC
// The virtual interrupt that the list registers signal.
enum signal vgic_signal(void);
// Updates the maintenance interrupt, and the fields of ICH_VMCR_EL2 whose
// values have limits, after a write to a System register.
void vgic_update(void);
#endif

#endif // ISAKIT_CPU_H
