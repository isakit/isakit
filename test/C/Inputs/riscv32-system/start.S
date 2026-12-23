// Entry and trap vector of the RV32 system program. The vector of both levels
// saves the registers that a call may change, calls the handler of its level,
// and resumes at the address that it returns.

.macro VECTOR name, handler, epc, return
.balign 4
.globl \name
\name:
  addi sp, sp, -64
  .set i, 0
  .irp r, ra, t0, t1, t2, a0, a1, a2, a3, a4, a5, a6, a7, t3, t4, t5, t6
  sw \r, 4 * i(sp)
  .set i, i + 1
  .endr
  call \handler
  csrw \epc, a0
  .set i, 0
  .irp r, ra, t0, t1, t2, a0, a1, a2, a3, a4, a5, a6, a7, t3, t4, t5, t6
  lw \r, 4 * i(sp)
  .set i, i + 1
  .endr
  addi sp, sp, 64
  \return
.endm

.section .text.init, "ax"
.globl _start
_start:
  lla sp, stack_top
  call main
1:
  j 1b

VECTOR machine_vector, machine_trap, mepc, mret
VECTOR supervisor_vector, supervisor_trap, sepc, sret

.bss
.balign 16
.space 16384
stack_top:
