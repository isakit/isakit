// A model whose roots read the PC but do not branch advances the PC after
// every instruction that retires, and one whose roots write the PC without
// Branchtypetaken, as when Hint_Branch is cut, has no stepAdvance, even when it
// declares a state with Branchtypetaken.
// REQUIRES: lean
// RUN: isakit-lean %s --namespace Pc --tests 10 -o %t.lean
// RUN: FileCheck %s < %t.lean
// RUN: cat %t.lean %S/Inputs/step_advance_pc.lean > %t.full.lean
// RUN: cd %isakit_lean && %lean %t.full.lean
// RUN: isakit-lean %S/Inputs/branch-without-type.mlir --namespace Br \
// RUN:   -o %t.br.lean 2>&1 | FileCheck %s --check-prefix=WARN
// RUN: FileCheck %s --check-prefix=NONE < %t.br.lean
// RUN: isakit-lean %S/Inputs/branch-declared-type.mlir --namespace Br \
// RUN:   -o %t.declared.lean 2>&1 | FileCheck %s --check-prefix=DECLARED
// RUN: FileCheck %s --check-prefix=NONE < %t.declared.lean

!O = !isa.enum<"Outcome", ["Retired"]>

// CHECK-LABEL: def stepAdvance
// CHECK-NEXT: match step s e instr with
// CHECK-NEXT: | ⟨o, s', e'⟩ =>
// CHECK-NEXT: ⟨o, { s' with PC := if o = .Retired then s.PC + 4 else s'.PC }, e'⟩

// WARN: lean warning: no stepAdvance, since the root jump writes the PC and the state has no Branchtypetaken
// DECLARED: lean warning: no stepAdvance, since the root jump writes the PC and not Branchtypetaken
// NONE-NOT: stepAdvance

func.func @adr(%pc: i64 {isa.input = "global:_PC"},
               %imm: i4 {isa.input = "encoding[3:0]"})
    -> (!O {isa.output = "outcome"}, i64 {isa.output = "global:X"})
    attributes {isa.encoding = "0000000000000000000000000000xxxx"} {
  %wide = arith.extui %imm : i4 to i64
  %x = comb.add %pc, %wide : i64
  %r = isa.enum.constant "Retired" : !O
  return %r, %x : !O, i64
}
