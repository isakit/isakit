// A root reads and updates an array of the state in its field when one
// version of the array is current at each point, and copies it otherwise.
// REQUIRES: c-compiler
// RUN: rm -rf %t && mkdir -p %t
// RUN: isakit-c %s -o %t/model.c --checks 60
// RUN: FileCheck %s < %t/model.c
// RUN: %cc -O1 %t/model.c %t/model-checks.c -o %t/checks
// RUN: %t/checks | FileCheck %s --check-prefix=RESULT

// CHECK-LABEL: isakit_outcome isakit_root_update(
// CHECK-NOT: = s->R;
// CHECK: = s->R.e[a0];
// CHECK: s->R.e[a0] =
// CHECK-NOT: s->R =
// CHECK: return

// CHECK-LABEL: isakit_outcome isakit_root_read(
// CHECK-NOT: = s->R;
// CHECK: = s->R.e[a0];
// CHECK: return

// CHECK-LABEL: isakit_outcome isakit_root_stale(
// CHECK: = s->R;
// CHECK: s->R =

// CHECK-LABEL: isakit_outcome isakit_root_cut(
// CHECK: = s->R;
// CHECK: s->R =

// RESULT: 60 of 60 checks passed

!O = !isa.enum<"Outcome", ["Retired"]>
!A = !hw.array<4xi8>
module attributes {isa.stage = "static"} {
  // Increments an element on one path of a branch.
  func.func @update(%e: i2 {isa.input = "encoding[1:0]"},
                    %r: !A {isa.input = "global:R"})
      -> (!O {isa.output = "outcome"}, !A {isa.output = "global:R"})
      attributes {isa.encoding = "000000000000000000000000000000xx"} {
    %c0 = hw.constant 0 : i2
    %c1 = hw.constant 1 : i8
    %x = hw.array_get %r[%e] : !A, i2
    %c = comb.icmp ne %e, %c0 : i2
    cf.cond_br %c, ^bb1, ^bb2(%r : !A)
  ^bb1:
    %y0 = comb.add %x, %c1 : i8
    %y = hw.array_inject %r[%e], %y0 : !A, i2
    cf.br ^bb2(%y : !A)
  ^bb2(%z: !A):
    %ok = isa.enum.constant "Retired" : !O
    return %ok, %z : !O, !A
  }
  // Reads an element after a cut without writing the array.
  func.func @read(%e: i2 {isa.input = "encoding[1:0]"},
                  %r: !A {isa.input = "global:R"})
      -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:B"})
      attributes {isa.encoding = "000000000000000000000000000001xx"} {
    isa.cut @Note(%e) : (i2) -> ()
    %x = hw.array_get %r[%e] : !A, i2
    %ok = isa.enum.constant "Retired" : !O
    return %ok, %x : !O, i8
  }
  // Reads the old version of the array after an update.
  func.func @stale(%e: i2 {isa.input = "encoding[1:0]"},
                   %r: !A {isa.input = "global:R"})
      -> (!O {isa.output = "outcome"}, !A {isa.output = "global:R"},
          i8 {isa.output = "global:B"})
      attributes {isa.encoding = "000000000000000000000000000010xx"} {
    %c0 = hw.constant 0 : i8
    %y = hw.array_inject %r[%e], %c0 : !A, i2
    %x = hw.array_get %r[%e] : !A, i2
    %ok = isa.enum.constant "Retired" : !O
    return %ok, %y, %x : !O, !A, i8
  }
  // Runs a cut, which may read the state, after an update.
  func.func @cut(%e: i2 {isa.input = "encoding[1:0]"},
                 %r: !A {isa.input = "global:R"})
      -> (!O {isa.output = "outcome"}, !A {isa.output = "global:R"})
      attributes {isa.encoding = "000000000000000000000000000011xx"} {
    %c0 = hw.constant 0 : i8
    %y = hw.array_inject %r[%e], %c0 : !A, i2
    isa.cut @Note(%e) : (i2) -> ()
    %ok = isa.enum.constant "Retired" : !O
    return %ok, %y : !O, !A
  }
}
