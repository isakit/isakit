// An encoding input of a root is a range of the window of its encoding.
// RUN: not isakit-lean %s -o /dev/null 2>&1 | FileCheck %s
// RUN: not isakit-c %s -o %t.c 2>&1 | FileCheck %s

// CHECK: error: the input encoding[23:8] of f is not a range of the window

!O = !isa.enum<"Outcome", ["Retired"]>

func.func @f(%e: i16 {isa.input = "encoding[23:8]"})
    -> (!O {isa.output = "outcome"})
    attributes {isa.encoding = "xxxxxxxx00000001"} {
  %o = isa.enum.constant "Retired" : !O
  return %o : !O
}
