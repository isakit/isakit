// The roots of a module share one window.
// RUN: not isakit-lean %s -o /dev/null 2>&1 | FileCheck %s

// CHECK: error: the encoding of g does not have the window of the other roots

!O = !isa.enum<"Outcome", ["Retired"]>

func.func @f() -> (!O {isa.output = "outcome"})
    attributes {isa.encoding = "xxxxxxxx00000001"} {
  %o = isa.enum.constant "Retired" : !O
  return %o : !O
}

func.func @g() -> (!O {isa.output = "outcome"})
    attributes {isa.encoding = "xxxxxxxxxxxxxxxxxxxxxxxx00000010"} {
  %o = isa.enum.constant "Retired" : !O
  return %o : !O
}
