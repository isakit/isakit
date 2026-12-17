// An argument whose isa.input names no encoding, implementation choice, or
// global is an error.
// RUN: not isakit-lean %s -o /dev/null 2>&1 | FileCheck %s

// CHECK: lean error: argument 1 of f has no valid isa.input

!O = !isa.enum<"Outcome", ["Retired"]>

func.func @f(%a: i8 {isa.input = "global:X"}, %b: i8 {isa.input = "X"})
    -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:X"}) {
  %o = isa.enum.constant "Retired" : !O
  return %o, %b : !O, i8
}
