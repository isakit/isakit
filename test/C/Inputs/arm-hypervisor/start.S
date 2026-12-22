// Entry and vectors of the hypervisor and of its guest. A vector saves the
// registers that a call may change and calls the handler of its level with the
// offset of the vector and the saved registers, and resumes at the address that
// it returns.

.section .text.start, "ax"
.global _start
_start:
  adrp x1, stack_top
  add x1, x1, :lo12:stack_top
  mov sp, x1
  adr x1, host_vectors
  msr vbar_el2, x1
  adr x1, guest_vectors
  msr vbar_el1, x1
  isb
  bl main
  // SYSTEM_OFF of PSCI.
  movz w0, #0x8400, lsl #16
  movk w0, #0x0008
  smc #0
1:
  b 1b

.macro VECTOR offset, common
  .balign 128
  sub sp, sp, #256
  stp x0, x1, [sp]
  mov x0, #\offset
  b \common
.endm

.macro VECTORS common
  .irp group, 0x000, 0x200, 0x400, 0x600
  .irp kind, 0x000, 0x080, 0x100, 0x180
  VECTOR \group+\kind, \common
  .endr
  .endr
.endm

.macro COMMON handler, elr
  stp x2, x3, [sp, #16]
  stp x4, x5, [sp, #32]
  stp x6, x7, [sp, #48]
  stp x8, x9, [sp, #64]
  stp x10, x11, [sp, #80]
  stp x12, x13, [sp, #96]
  stp x14, x15, [sp, #112]
  stp x16, x17, [sp, #128]
  stp x18, x30, [sp, #144]
  mov x1, sp
  bl \handler
  msr \elr, x0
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
.endm

.balign 2048
host_vectors:
  VECTORS host_common
host_common:
  COMMON handle_host, elr_el2

.balign 2048
guest_vectors:
  VECTORS guest_common
guest_common:
  COMMON handle_guest, elr_el1

// void run(uint64_t entry, uint64_t stack, uint64_t spsr): runs code at a lower
// level until a handler of the hypervisor returns to run_done.
.global run
run:
  stp x29, x30, [sp, #-96]!
  stp x19, x20, [sp, #16]
  stp x21, x22, [sp, #32]
  stp x23, x24, [sp, #48]
  stp x25, x26, [sp, #64]
  stp x27, x28, [sp, #80]
  msr elr_el2, x0
  msr sp_el1, x1
  msr spsr_el2, x2
  isb
  eret

.global run_done
run_done:
  ldp x19, x20, [sp, #16]
  ldp x21, x22, [sp, #32]
  ldp x23, x24, [sp, #48]
  ldp x25, x26, [sp, #64]
  ldp x27, x28, [sp, #80]
  ldp x29, x30, [sp], #96
  ret

// Code for EL0 without an EL1.
.global user_code
user_code:
  svc #5
