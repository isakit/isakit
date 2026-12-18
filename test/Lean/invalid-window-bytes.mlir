// The encoding of a root is a window of whole bytes.
// RUN: not isakit-lean %s -o /dev/null 2>&1 | FileCheck %s

// CHECK: error: the encoding of f is not a window of whole bytes

!O = !isa.enum<"Outcome", ["Retired"]>

func.func @f() -> (!O {isa.output = "outcome"})
    attributes {isa.encoding = "xxxx00000001"} {
  %o = isa.enum.constant "Retired" : !O
  return %o : !O
}
