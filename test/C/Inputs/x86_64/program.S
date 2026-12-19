# Prints values computed with integer, x87, SSE2, string, and CPUID
# instructions, with the prefixes that the runtime removes or reorders when
# the encoding tree has no form with them, and exits with status 3.
  .globl _start
_start:
  endbr64
  mov (%rsp), %rbx
  lea argc(%rip), %rdi
  mov %rbx, %rsi
  call print

  # The sum of 1 to 100.
  xor %eax, %eax
  mov $100, %ecx
1:
  add %rcx, %rax
  dec %ecx
  jnz 1b
  lea sum(%rip), %rdi
  mov %rax, %rsi
  call print

  # A signed product and quotient.
  mov $-123456, %rax
  mov $7, %rcx
  imul %rcx, %rax
  cqo
  mov $3, %rcx
  idiv %rcx
  lea quotient(%rip), %rdi
  mov %rax, %rsi
  call print

  # A load through FS after arch_prctl sets its base.
  mov $158, %eax
  mov $0x1002, %edi
  lea tls(%rip), %rsi
  syscall
  mov %fs:8, %rsi
  lea fs(%rip), %rdi
  call print

  # 3 * 2.5 with the x87 FPU, rounded to nearest even.
  finit
  fildl three(%rip)
  fldl two_and_half(%rip)
  fmulp
  fistpl scratch(%rip)
  lea x87(%rip), %rdi
  movslq scratch(%rip), %rsi
  call print

  # The square root of 2000000 with SSE2, truncated.
  mov $2000000, %eax
  cvtsi2sd %eax, %xmm0
  sqrtsd %xmm0, %xmm0
  cvttsd2si %xmm0, %rsi
  lea sse(%rip), %rdi
  call print

  # A copy of a string with REP MOVSB.
  lea copied(%rip), %rsi
  lea buffer(%rip), %rdi
  mov $7, %ecx
  rep movsb
  mov $1, %edi
  lea buffer(%rip), %rsi
  mov $7, %edx
  mov $1, %eax
  syscall

  # TZCNT, which runs as BSF without BMI1, and a call of a function that
  # returns with REP RET, after padding with a CS override.
  mov $0x50, %eax
  tzcnt %eax, %esi
  .byte 0x66, 0x2e, 0x0f, 0x1f, 0x84, 0x00, 0x00, 0x00, 0x00, 0x00
  call identity
  lea bsf(%rip), %rdi
  call print

  # A repeated MOVSB with a CS override after REP, a load through FS with
  # LODSB, and ADDSD with 66 before F2, which leaves the upper lane.
  lea prefixed(%rip), %rsi
  lea buffer(%rip), %rdi
  mov $7, %ecx
  .byte 0xf3, 0x2e, 0xa4
  mov $1, %edi
  lea buffer(%rip), %rsi
  mov $7, %edx
  mov $1, %eax
  syscall
  mov $8, %esi
  .byte 0x64, 0xac
  movzbl %al, %esi
  lea lodsb(%rip), %rdi
  call print
  movapd pair1(%rip), %xmm0
  movapd pair2(%rip), %xmm1
  .byte 0x66, 0xf2, 0x0f, 0x58, 0xc1
  unpckhpd %xmm0, %xmm0
  cvttsd2si %xmm0, %rsi
  lea addsd(%rip), %rdi
  call print

  # XACQUIRE before a locked CMPXCHG and BND before a JMP, which the
  # processor ignores without HLE and MPX, and PUSH with 66 and REX.W, which
  # keeps 64 bits.
  movl $5, scratch(%rip)
  mov $5, %eax
  mov $9, %ecx
  xacquire lock cmpxchg %ecx, scratch(%rip)
  .byte 0xf2, 0xeb, 0x00
  movslq scratch(%rip), %rsi
  lea hle(%rip), %rdi
  call print
  .byte 0x66, 0x48, 0x6a, 0x07
  pop %rsi
  lea push(%rip), %rdi
  call print

  # The vendor of CPUID.
  xor %eax, %eax
  cpuid
  mov %ebx, vendor(%rip)
  mov %edx, vendor+4(%rip)
  mov %ecx, vendor+8(%rip)
  mov $1, %edi
  lea vendor(%rip), %rsi
  mov $13, %edx
  mov $1, %eax
  syscall

  mov $3, %edi
  mov $231, %eax
  syscall

identity:
  .byte 0xf3
  ret

# Prints the label at rdi, a space, and the signed decimal value of rsi.
print:
  push %rbx
  push %r12
  mov %rsi, %r12
  mov %rdi, %rsi
  xor %edx, %edx
2:
  cmpb $0, (%rsi,%rdx)
  je 3f
  inc %rdx
  jmp 2b
3:
  mov $1, %edi
  mov $1, %eax
  syscall
  lea digits+31(%rip), %rbx
  movb $10, (%rbx)
  mov %r12, %rax
  test %rax, %rax
  jns 4f
  neg %rax
4:
  mov $10, %rcx
5:
  dec %rbx
  xor %edx, %edx
  div %rcx
  add $48, %dl
  mov %dl, (%rbx)
  test %rax, %rax
  jnz 5b
  test %r12, %r12
  jns 6f
  dec %rbx
  movb $45, (%rbx)
6:
  dec %rbx
  movb $32, (%rbx)
  mov $1, %edi
  mov %rbx, %rsi
  lea digits+32(%rip), %rdx
  sub %rbx, %rdx
  mov $1, %eax
  syscall
  pop %r12
  pop %rbx
  ret

  .section .rodata
argc: .asciz "argc"
sum: .asciz "sum"
quotient: .asciz "quotient"
fs: .asciz "fs"
x87: .asciz "x87"
sse: .asciz "sse"
bsf: .asciz "bsf"
copied: .ascii "copied\n"
prefixed: .ascii "prefix\n"
lodsb: .asciz "lodsb"
addsd: .asciz "addsd"
hle: .asciz "hle"
push: .asciz "push"
three: .long 3
two_and_half: .double 2.5
tls: .quad 0, 4242
  .balign 16
pair1: .double 3.0, 5.0
pair2: .double 10.0, 20.0

  .data
scratch: .long 0
buffer: .zero 8
vendor: .ascii "............\n"
digits: .zero 32
