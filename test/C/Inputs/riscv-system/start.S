// Entry and trap vectors of the system program. Each vector saves the
// caller-saved registers and calls a handler with the cause, the trap value,
// and the address of the trap, and resumes at the address it returns.

.macro SAVE
  addi sp, sp, -144
  sd ra, 0(sp)
  sd t0, 8(sp)
  sd t1, 16(sp)
  sd t2, 24(sp)
  sd a0, 32(sp)
  sd a1, 40(sp)
  sd a2, 48(sp)
  sd a3, 56(sp)
  sd a4, 64(sp)
  sd a5, 72(sp)
  sd a6, 80(sp)
  sd a7, 88(sp)
  sd t3, 96(sp)
  sd t4, 104(sp)
  sd t5, 112(sp)
  sd t6, 120(sp)
.endm

.macro RESTORE
  ld ra, 0(sp)
  ld t0, 8(sp)
  ld t1, 16(sp)
  ld t2, 24(sp)
  ld a0, 32(sp)
  ld a1, 40(sp)
  ld a2, 48(sp)
  ld a3, 56(sp)
  ld a4, 64(sp)
  ld a5, 72(sp)
  ld a6, 80(sp)
  ld a7, 88(sp)
  ld t3, 96(sp)
  ld t4, 104(sp)
  ld t5, 112(sp)
  ld t6, 120(sp)
  addi sp, sp, 144
.endm

.section .text.init, "ax"
.globl _start
_start:
  lla sp, stack_top
  call main
1:
  j 1b

.balign 4
.globl machine_vector
machine_vector:
  SAVE
  csrr a0, mcause
  csrr a1, mtval
  csrr a2, mepc
  call machine_trap
  csrw mepc, a0
  RESTORE
  mret

.balign 4
.globl supervisor_vector
supervisor_vector:
  SAVE
  csrr a0, scause
  csrr a1, stval
  csrr a2, sepc
  call supervisor_trap
  csrw sepc, a0
  RESTORE
  sret

.bss
.balign 16
.space 16384
stack_top:

.data
.balign 64
.globl tohost
tohost:
  .dword 0
