// A model whose roots read the PC has stepAdvance, which advances the PC past
// an instruction that retires without branching, keeps the target of a
// branch, and keeps the PC of an instruction that traps. The operands of a cut take the names of the arguments of its
// callee, and the namespace of the model may be dotted.
// REQUIRES: lean
// RUN: isakit-lean %s --namespace Model.Core --tests 10 -o %t.lean
// RUN: FileCheck %s < %t.lean
// RUN: cat %t.lean %S/Inputs/step_advance.lean > %t.full.lean
// RUN: cd %isakit_lean && %lean %t.full.lean

!O = !isa.enum<"Outcome", ["Retired"]>
!B = !isa.enum<"BranchType", ["BranchType_DIR", "BranchType_UNKNOWN"]>
!T = !isa.enum<"Outcome", ["Cut_Trap"]>

// CHECK: namespace Model.Core
// CHECK: Store : E → (address : BitVec 4) → BitVec 8 → E
// CHECK-LABEL: def stepAdvance
// CHECK: match step { s with Branchtypetaken := BranchType.BranchType_UNKNOWN } e instr with
// CHECK-NEXT: | ⟨o, s', e', p_Trap⟩ =>
// CHECK-NEXT: ⟨o, { s' with
// CHECK-NEXT: PC := if s'.Branchtypetaken = BranchType.BranchType_UNKNOWN then
// CHECK-NEXT: (if o = .Retired then s.PC + 4 else s'.PC) else s'.PC,
// CHECK-NEXT: Branchtypetaken := if s'.Branchtypetaken = BranchType.BranchType_UNKNOWN then s.Branchtypetaken
// CHECK-NEXT: else s'.Branchtypetaken }, e', p_Trap⟩
// CHECK: end Model.Core

func.func @inc(%x: i8 {isa.input = "global:X"},
               %a: i4 {isa.input = "encoding[3:0]"})
    -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:X"})
    attributes {isa.encoding = "0000000000000000000000000000xxxx"} {
  %one = hw.constant 1 : i8
  %y = comb.add %x, %one : i8
  isa.cut @Store(%a, %y) {isa.names = ["address", ""]} : (i4, i8) -> ()
  %r = isa.enum.constant "Retired" : !O
  return %r, %y : !O, i8
}

func.func @jump(%pc: i64 {isa.input = "global:_PC"},
                %imm: i4 {isa.input = "encoding[3:0]"})
    -> (!O {isa.output = "outcome"}, i64 {isa.output = "global:_PC"},
        !B {isa.output = "global:Branchtypetaken"})
    attributes {isa.encoding = "0001000000000000000000000000xxxx"} {
  %wide = arith.extui %imm : i4 to i64
  %two = hw.constant 2 : i64
  %offset = comb.shl %wide, %two : i64
  %target = comb.add %pc, %offset : i64
  %dir = isa.enum.constant "BranchType_DIR" : !B
  %r = isa.enum.constant "Retired" : !O
  return %r, %target, %dir : !O, i64, !B
}

func.func @trap(%imm: i4 {isa.input = "encoding[3:0]"})
    -> (!T {isa.output = "outcome"}, i4 {isa.output = "payload:Trap"})
    attributes {isa.encoding = "0010000000000000000000000000xxxx"} {
  %r = isa.enum.constant "Cut_Trap" : !T
  return %r, %imm : !T, i4
}
