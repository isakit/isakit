// Entry and vectors of the system program. A vector saves the registers that a
// call may change and calls handle_exception with the offset of the vector,
// and resumes at the address that it returns.

.section .text.start, "ax"
.global _start
_start:
  adrp x1, stack_top
  add x1, x1, :lo12:stack_top
  mov sp, x1
  adr x1, vectors
  msr vbar_el1, x1
  isb
  bl main
  // SYSTEM_OFF of PSCI.
  movz w0, #0x8400, lsl #16
  movk w0, #0x0008
  hvc #0
1:
  b 1b

.macro VECTOR offset
  .balign 128
  sub sp, sp, #256
  stp x0, x1, [sp]
  mov x0, #\offset
  b common
.endm

.balign 2048
vectors:
  VECTOR 0x000
  VECTOR 0x080
  VECTOR 0x100
  VECTOR 0x180
  VECTOR 0x200
  VECTOR 0x280
  VECTOR 0x300
  VECTOR 0x380
  VECTOR 0x400
  VECTOR 0x480
  VECTOR 0x500
  VECTOR 0x580
  VECTOR 0x600
  VECTOR 0x680
  VECTOR 0x700
  VECTOR 0x780

common:
  stp x2, x3, [sp, #16]
  stp x4, x5, [sp, #32]
  stp x6, x7, [sp, #48]
  stp x8, x9, [sp, #64]
  stp x10, x11, [sp, #80]
  stp x12, x13, [sp, #96]
  stp x14, x15, [sp, #112]
  stp x16, x17, [sp, #128]
  stp x18, x30, [sp, #144]
  bl handle_exception
  msr elr_el1, x0
  ldp x2, x3, [sp, #16]
  ldp x4, x5, [sp, #32]
  ldp x6, x7, [sp, #48]
  ldp x8, x9, [sp, #64]
  ldp x10, x11, [sp, #80]
  ldp x12, x13, [sp, #96]
  ldp x14, x15, [sp, #112]
  ldp x16, x17, [sp, #128]
  ldp x18, x30, [sp, #144]
  ldp x0, x1, [sp]
  add sp, sp, #256
  eret

// void run_user(uint64_t entry, uint64_t stack, uint64_t spsr): runs code at EL0
// until the handler of an exception returns to user_done.
.global run_user
run_user:
  stp x29, x30, [sp, #-96]!
  stp x19, x20, [sp, #16]
  stp x21, x22, [sp, #32]
  stp x23, x24, [sp, #48]
  stp x25, x26, [sp, #64]
  stp x27, x28, [sp, #80]
  msr elr_el1, x0
  msr sp_el0, x1
  msr spsr_el1, x2
  isb
  eret

.global user_done
user_done:
  ldp x19, x20, [sp, #16]
  ldp x21, x22, [sp, #32]
  ldp x23, x24, [sp, #48]
  ldp x25, x26, [sp, #64]
  ldp x27, x28, [sp, #80]
  ldp x29, x30, [sp], #96
  ret

// Code for EL0, on a page of its own.
.balign 4096
.global user_code
user_code:
  // A counter that EL1 traps.
  mrs x1, cntvct_el0
  // An access to a page of EL1.
  ldr x1, [x20]
  // A register of EL1, which is UNDEFINED.
  mrs x1, sctlr_el1
  // A store to a read-only page.
  str x1, [x21]
  svc #0x42

// Code that EL1 steps through, with a branch.
.balign 128
.global user_steps
user_steps:
  mov x1, #1
  b 1f
  mov x1, #2
1:
  add x1, x1, #1
  svc #0x43
.balign 4096
