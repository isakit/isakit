// A result without an isa.output is an error.
// RUN: not isakit-lean %s -o /dev/null 2>&1 | FileCheck %s

// CHECK: lean error: result 1 of f has no valid isa.output

!O = !isa.enum<"Outcome", ["Retired"]>

func.func @f(%a: i8 {isa.input = "global:X"})
    -> (!O {isa.output = "outcome"}, i8) {
  %o = isa.enum.constant "Retired" : !O
  return %o, %a : !O, i8
}
