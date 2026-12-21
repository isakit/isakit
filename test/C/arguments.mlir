// A root that takes arguments reads them from a structure of arguments and
// writes its result to a structure of results, and the checks compare it
// with the interpreter on random arguments. A root that reads no argument and
// returns no result has the same signature, and two leaves whose paths give
// the same identifier have distinct fields. The Lean and SMT-LIB backends do
// not take such a root.
// REQUIRES: c-compiler
// RUN: rm -rf %t && mkdir -p %t
// RUN: isakit-c %s -o %t/arguments.c --checks 200
// RUN: FileCheck %s < %t/arguments.h
// RUN: %cc -O1 %t/arguments.c %t/arguments-checks.c -o %t/checks
// RUN: %t/checks | FileCheck %s --check-prefix=RESULT
// RUN: not isakit-lean %s -o %t/arguments.lean 2>&1 \
// RUN:   | FileCheck %s --check-prefix=LEAN
// RUN: not isakit-smt %s --root locate -o %t/arguments.smt2 2>&1 \
// RUN:   | FileCheck %s --check-prefix=SMT

// CHECK-LABEL: struct isakit_root_locate_args {
// CHECK-NEXT: isakit_b16 base;
// CHECK-NEXT: isakit_b8 offset;
// CHECK-NEXT: };
// CHECK-LABEL: struct isakit_root_locate_result {
// CHECK-NEXT: isakit_b16 addr;
// CHECK-NEXT: isakit_b1 crossed;
// CHECK-NEXT: };
// CHECK: isakit_outcome isakit_root_locate(struct isakit_state *s, const struct isakit_root_locate_args *a, struct isakit_root_locate_result *r);
// CHECK-LABEL: struct isakit_root_tick_args {
// CHECK-NEXT: char unused;
// CHECK-NEXT: };
// CHECK-LABEL: struct isakit_root_tick_result {
// CHECK-NEXT: char unused;
// CHECK-NEXT: };
// CHECK: isakit_outcome isakit_root_tick(struct isakit_state *s, const struct isakit_root_tick_args *a, struct isakit_root_tick_result *r);
// CHECK-LABEL: struct isakit_root_sum_args {
// CHECK-NEXT: isakit_b4 p_lo;
// CHECK-NEXT: isakit_b4 p_lo_1;
// CHECK-NEXT: };
// CHECK-LABEL: struct isakit_root_sum_result {
// CHECK-NEXT: isakit_b4 value;
// CHECK-NEXT: };
// CHECK: isakit_outcome isakit_root_sum(struct isakit_state *s, const struct isakit_root_sum_args *a, struct isakit_root_sum_result *r);
// RESULT: 200 of 200 checks passed
// LEAN: the Lean backend does not support the root locate, which takes arguments
// SMT: the SMT-LIB backend does not support the root locate, which takes arguments

!O = !isa.enum<"Outcome", ["Retired"]>

func.func @locate(%base: i16 {isa.input = "argument:base"},
                  %offset: i8 {isa.input = "argument:offset"},
                  %count: i8 {isa.input = "global:Count"})
    -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:Count"},
        i16 {isa.output = "result:addr"},
        i1 {isa.output = "result:crossed"})
    attributes {isa.typed} {
  %zero = hw.constant 0 : i8
  %wide = comb.concat %zero, %offset : i8, i8
  %addr = comb.add %base, %wide : i16
  %crossed = comb.icmp ult %addr, %base : i16
  %one = hw.constant 1 : i8
  %next = comb.add %count, %one : i8
  %r = isa.enum.constant "Retired" : !O
  return %r, %next, %addr, %crossed : !O, i8, i16, i1
}

func.func @tick(%count: i8 {isa.input = "global:Count"})
    -> (!O {isa.output = "outcome"}, i8 {isa.output = "global:Count"})
    attributes {isa.typed} {
  %one = hw.constant 1 : i8
  %next = comb.add %count, %one : i8
  %r = isa.enum.constant "Retired" : !O
  return %r, %next : !O, i8
}

func.func @sum(%field: i4 {isa.input = "argument:p.lo"},
               %other: i4 {isa.input = "argument:p_lo"})
    -> (!O {isa.output = "outcome"}, i4 {isa.output = "result"})
    attributes {isa.typed} {
  %sum = comb.add %field, %other : i4
  %r = isa.enum.constant "Retired" : !O
  return %r, %sum : !O, i4
}
