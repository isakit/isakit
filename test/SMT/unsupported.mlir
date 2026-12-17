// Roots with a cut or a choice are errors.
// RUN: not isakit-smt %s --root cut 2>&1 | FileCheck %s --check-prefix=CUT
// RUN: not isakit-smt %s --root choice 2>&1 | FileCheck %s --check-prefix=CHOICE

// CUT: smt error: the SMT backend does not support isa.cut
// CHOICE: smt error: the SMT backend does not support isa.arbitrary

!O = !isa.enum<"Outcome", ["Retired"]>

func.func @cut(%a: i4 {isa.input = "global:A"})
    -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:V"}) {
  %v = isa.cut @Load(%a) parameters [8] : (i4) -> i8
  %r = isa.enum.constant "Retired" : !O
  return %r, %v : !O, i8
}

func.func @choice() -> (!O {isa.output = "outcome"},
                        i8 {isa.output = "global:V"}) {
  %v = isa.arbitrary : i8
  %r = isa.enum.constant "Retired" : !O
  return %r, %v : !O, i8
}
