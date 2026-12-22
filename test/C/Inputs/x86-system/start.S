// Starts the system program in 64-bit mode at start64, or at the PVH entry of
// QEMU in protected mode, and holds the code that C cannot express.

.section .note.Xen, "a"
  .long 4, 4, 18
  .asciz "Xen"
  .long start32

.section .text.start, "ax"
.code32
start32:
  cli
  mov $pml4, %eax
  mov %eax, %cr3
  mov $0x620, %eax
  mov %eax, %cr4
  mov $0xc0000080, %ecx
  xor %edx, %edx
  mov $0x100, %eax
  wrmsr
  mov $0x80000033, %eax
  mov %eax, %cr0
  lgdt gdt_desc
  ljmp $8, $start64

.code64
.globl start64
start64:
  mov $pml4, %eax
  mov %rax, %cr3
  mov $stack_top, %rsp
  lgdt gdt_desc
  push $8
  push $1f
  lretq
1:
  xor %eax, %eax
  mov %eax, %ds
  mov %eax, %es
  mov %eax, %fs
  mov %eax, %gs
  mov $0x10, %eax
  mov %eax, %ss
  mov $0x80010033, %eax
  mov %rax, %cr0
  push $2
  popfq
  call main
  // The debug exit of QEMU, which ends the program.
  mov $0xf4, %edx
  xor %eax, %eax
  outb %al, %dx
1:
  hlt
  jmp 1b

// The entries of the vectors, 16 bytes each, which push an error code of zero
// for the events without one.
.balign 16
.globl vectors
vectors:
.set vector, 0
.rept 256
  .balign 16
  .if !(vector == 8 || (vector >= 10 && vector <= 14) || vector == 17)
  pushq $0
  .endif
  pushq $vector
  jmp common
  .set vector, vector + 1
.endr

common:
  push %rax
  push %rbx
  push %rcx
  push %rdx
  push %rsi
  push %rdi
  push %rbp
  push %r8
  push %r9
  push %r10
  push %r11
  push %r12
  push %r13
  push %r14
  push %r15
  cld
  mov %rsp, %rdi
  mov %rsp, %rbx
  and $-16, %rsp
  call handle_event
  mov %rbx, %rsp
  pop %r15
  pop %r14
  pop %r13
  pop %r12
  pop %r11
  pop %r10
  pop %r9
  pop %r8
  pop %rbp
  pop %rdi
  pop %rsi
  pop %rdx
  pop %rcx
  pop %rbx
  pop %rax
  add $16, %rsp
  iretq

// void enter(const uint64_t frame[5]) returns with IRETQ to the frame, and
// returns to its caller once an event handler continues at leave.
.globl enter, enter_iret, leave
enter:
  push %rbx
  push %rbp
  push %r12
  push %r13
  push %r14
  push %r15
  mov %rsp, kernel_rsp
  pushq 32(%rdi)
  pushq 24(%rdi)
  pushq 16(%rdi)
  pushq 8(%rdi)
  pushq (%rdi)
enter_iret:
  iretq
leave:
  mov kernel_rsp, %rsp
  mov $0x10, %eax
  mov %eax, %ss
  pop %r15
  pop %r14
  pop %r13
  pop %r12
  pop %rbp
  pop %rbx
  ret

.globl syscall_entry
syscall_entry:
  mov %rsp, user_rsp
  mov $syscall_stack_top, %rsp
  push %rcx
  push %r11
  push %rax
  mov %rsp, %rdi
  call handle_syscall
  pop %rax
  pop %r11
  pop %rcx
  mov user_rsp, %rsp
  sysretq

// The programs of CPL 3, which run at the start of a page. The end of a
// program is that of the next one.
.section .rodata
.macro USER name
.globl \name
\name:
.endm
USER u_int
  mov $5, %eax
  int $0x80
  mov $99, %eax
  int $0x80
USER u_gate
  int $0x85
USER u_int3
  int3
USER u_hlt
  hlt
USER u_cli
  cli
  ud2
USER u_sti
  sti
  nop
  cli
  ud2
USER u_in8
  mov $0x3fd, %edx
  in %dx, %al
  ud2
USER u_in16
  mov $0x3fc, %edx
  in %dx, %ax
  ud2
USER u_out8
  mov $0x3fe, %edx
  out %al, %dx
  ud2
USER u_in_immediate
  in $0x40, %al
  ud2
USER u_in_wide
  mov $0x3fc, %edx
  .byte 0x66, 0x48, 0xed
  ud2
USER u_rdmsr
  mov $0xc0000080, %ecx
  rdmsr
USER u_wrmsr
  mov $0xc0000080, %ecx
  wrmsr
USER u_cr
  mov %cr0, %rax
USER u_dr
  mov %db0, %rax
USER u_lgdt
  lgdt (%rsp)
USER u_ltr
  ltr %ax
USER u_str
  str %eax
  cmp $0x30, %eax
  jne 1f
  ud2
1:
USER u_invlpg
  invlpg (%rax)
USER u_swapgs
  swapgs
USER u_sysret
  sysretq
USER u_wbinvd
  wbinvd
USER u_clts
  clts
USER u_read
  mov 0x100000, %rax
USER u_write
  movq $1, 0x1000000
USER u_fetch
  mov $0x100000, %eax
  jmp *%rax
USER u_canonical
  mov $0x800000000000, %rax
  jmp *%rax
USER u_popf
  pushq $0x3202
  popfq
  ud2
USER u_iret
  mov %rsp, %rcx
  pushq $0x23
  push %rcx
  pushq $0x203202
  pushq $0x2b
  lea 1f(%rip), %rax
  push %rax
  iretq
1:
  ud2
USER u_iret0
  pushq $0x10
  pushq $0
  pushq $2
  pushq $8
  pushq $0
  iretq
USER u_syscall
  mov $7, %eax
  syscall
  mov %cs, %ecx
  mov %ss, %edx
  int $0x80
  mov $99, %eax
  int $0x80
USER u_misaligned
  mov 1(%rsp), %eax
  ud2
USER u_segments
  mov %ds, %eax
  mov %fs, %ecx
  int $0x80
  mov $0x23, %eax
  mov %eax, %ds
  mov $0x10, %eax
  mov %eax, %ds
USER u_read_window
  mov 0x1002000, %rax
USER u_end

.bss
.balign 16
  .skip 16384
stack_top:
  .skip 4096
syscall_stack_top:
.globl ist_stack, ist_stack_top, user_event_stack_top
ist_stack:
  .skip 8192
ist_stack_top:
  .skip 8192
user_event_stack_top:
kernel_rsp:
  .skip 8
user_rsp:
  .skip 8

.section .tables, "aw"
.balign 4096
.globl pml4, pdpt, pd, pt
// The first 16 MiB are mapped to themselves for the supervisor, and pt maps the
// 2 MiB after them.
pml4:
  .quad pdpt + 7
  .fill 511, 8, 0
pdpt:
  .quad pd + 7
  .fill 511, 8, 0
pd:
.set page, 0
.rept 8
  .quad page * 0x200000 + 0x83
  .set page, page + 1
.endr
  .quad pt + 7
  .fill 503, 8, 0
pt:
  .fill 512, 8, 0

.data
.balign 16
.globl gdt
gdt:
  .quad 0
  .quad 0x00af9a000000ffff // 08: supervisor code
  .quad 0x00cf92000000ffff // 10: supervisor data
  .quad 0x00cffa000000ffff // 18: user code of 32 bits
  .quad 0x00cff2000000ffff // 20: user data
  .quad 0x00affa000000ffff // 28: user code
  .quad 0, 0               // 30: the TSS
  .quad 0x00cf12000000ffff // 40: data, not present
  .quad 0x00af9e000000ffff // 48: conforming code
  .quad 0x00cf90000000ffff // 50: read-only data
  .quad 0x00af1a000000ffff // 58: code, not present
gdt_end:
gdt_desc:
  .word gdt_end - gdt - 1
  .quad gdt
