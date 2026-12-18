// An exclusion of a root has the width of the window of its encoding.
// RUN: not isakit-lean %s -o /dev/null 2>&1 | FileCheck %s
// RUN: not isakit-c %s -o %t.c 2>&1 | FileCheck %s

// CHECK: error: an exclusion of f does not have the window of its encoding

!O = !isa.enum<"Outcome", ["Retired"]>

func.func @f(%e: i8 {isa.input = "encoding[15:8]"})
    -> (!O {isa.output = "outcome"})
    attributes {isa.encoding = "xxxxxxxx00000001",
                isa.exclude = ["xxxxxxxxxxxxxxxxxxxxxxxx00000001"]} {
  %o = isa.enum.constant "Retired" : !O
  return %o : !O
}
