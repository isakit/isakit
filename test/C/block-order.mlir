// A value may be defined in a block that comes after its use in the region,
// as long as its definition dominates the use.
// REQUIRES: c-compiler
// RUN: rm -rf %t && mkdir -p %t
// RUN: isakit-c %s -o %t/order.c --checks 20
// RUN: %cc -O1 %t/order.c %t/order-checks.c -o %t/checks
// RUN: %t/checks | FileCheck %s

// CHECK: 20 of 20 checks passed

!O = !isa.enum<"Outcome", ["Retired"]>
module attributes {isa.stage = "static"} {
  func.func @f(%a: i8 {isa.input = "encoding[7:0]"})
      -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:A"})
      attributes {isa.encoding = "011000000000000000000000xxxxxxxx"} {
    cf.br ^bb2
  ^bb1:
    %r = isa.enum.constant "Retired" : !O
    return %r, %x : !O, i8
  ^bb2:
    %x = comb.add %a, %a : i8
    cf.br ^bb1
  }
}
