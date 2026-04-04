// RUN: %asl-compile %features %instructions/ADD_addsub_imm.asl -o %t/add_imm_gen.c
// RUN: %cc -Wall -Wno-unused-variable -I %runtime -O2 -o %t/add_imm %t/add_imm_gen.c %s
// RUN: %t/add_imm

#include "aslrt.h"
#include <assert.h>
#include <stdio.h>

void instr_ADD_addsub_imm(aslrt_state_t *s, bv_t instruction);

int main(void) {
  aslrt_state_t s;
  aslrt_init(&s);

  // ADD X0, X1, #42 (64-bit)
  s.regs[1] = 100;
  instr_ADD_addsub_imm(&s, bv(32, 0x9100A820));
  assert(s.regs[0] == 142);

  // ADD X2, X3, #0 (64-bit, zero immediate)
  s.regs[3] = 999;
  instr_ADD_addsub_imm(&s, bv(32, 0x91000062));
  assert(s.regs[2] == 999);

  // ADD W4, W5, #1 (32-bit)
  s.regs[5] = 0xFFFFFFFF;
  instr_ADD_addsub_imm(&s, bv(32, 0x110004A4));
  assert(s.regs[4] == 0); // wraps in 32-bit

  // ADD X6, SP, #16 (SP-relative, 64-bit)
  s.sp = 0x1000;
  instr_ADD_addsub_imm(&s, bv(32, 0x910043E6));
  assert(s.regs[6] == 0x1010);

  // ADD SP, SP, #32 (write to SP)
  s.sp = 0x2000;
  instr_ADD_addsub_imm(&s, bv(32, 0x910083FF));
  assert(s.sp == 0x2020);

  // ADD X7, X8, #1, LSL #12 (shifted immediate)
  s.regs[8] = 0;
  instr_ADD_addsub_imm(&s, bv(32, 0x91400507));
  assert(s.regs[7] == 0x1000);

  aslrt_free(&s);
  printf("PASS: add_imm\n");
  return 0;
}
