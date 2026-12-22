// A program that neither ends nor reads the serial port.
.section .text.init, "ax"
.globl _start
_start:
  j _start
