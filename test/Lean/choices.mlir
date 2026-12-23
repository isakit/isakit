// The flat memory environment of a model takes each choice from the choices of
// the environment, and every combination of their values is possible.
// REQUIRES: lean
// RUN: isakit-lean %s --namespace Choices -o %t.lean
// RUN: FileCheck %s < %t.lean
// RUN: cat %t.lean %S/Inputs/choices.lean > %t.full.lean
// RUN: cd %isakit_lean && %lean %t.full.lean

!O = !isa.enum<"Outcome", ["Retired"]>
!K = !isa.enum<"Kind", ["A", "B", "C"]>

// CHECK-LABEL: instance memoryEnv : Env Isakit.MemEnv where
// CHECK-DAG: arbitrary m n := (m.chosen, BitVec.ofNat n m.choice)
// CHECK-DAG: arbitrary_Kind m := (m.chosen, match m.choice with | 0 => Kind.A | 1 => Kind.B | _ => Kind.C)
// CHECK-DAG: arbitrary_Bool m := (m.chosen, m.choice != 0)

func.func @choose()
    -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:X"},
        !K {isa.output = "global:K"}, i1 {isa.output = "global:B"})
    attributes {isa.encoding = "00000000000000000000000000000000"} {
  %x = isa.arbitrary : i8
  %k = isa.arbitrary : !K
  %b = isa.arbitrary : i1
  %r = isa.enum.constant "Retired" : !O
  return %r, %x, %k, %b : !O, i8, !K, i1
}
