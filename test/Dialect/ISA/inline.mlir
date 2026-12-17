// RUN: isakit-opt %s --inline --canonicalize --cse | FileCheck %s

isa.exception_type @E : !hw.struct<>

func.func private @throws() -> !ap.int {
  %p = hw.struct_create () : !hw.struct<>
  %e = isa.exception.create @E(%p) : !hw.struct<>
  isa.throw %e
}

func.func private @fails() -> !ap.int {
  isa.unreachable "failed" UNR
}

func.func private @adds(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %l = var.local : !var.ref<!ap.int>
  %s = ap.int.add %a, %b
  var.store %s, %l : !var.ref<!ap.int>
  %r = var.load %l : !var.ref<!ap.int>
  return %r : !ap.int
}

// An exception raised by an inlined callee leaves the caller.
// CHECK-LABEL: func.func @call_throws
// CHECK-NOT: call
// CHECK: isa.throw
func.func @call_throws() -> !ap.int {
  %r = func.call @throws() : () -> !ap.int
  return %r : !ap.int
}

// CHECK-LABEL: func.func @call_fails
// CHECK-NOT: call
// CHECK: isa.unreachable "failed"
func.func @call_fails() -> !ap.int {
  %r = func.call @fails() : () -> !ap.int
  return %r : !ap.int
}

// CHECK-LABEL: func.func @call_adds
// CHECK-NOT: call
// CHECK: ap.int.add
func.func @call_adds(%a: !ap.int) -> !ap.int {
  %r = func.call @adds(%a, %a) : (!ap.int, !ap.int) -> !ap.int
  return %r : !ap.int
}

// Calls through isa.invoke are not inlined.
// CHECK-LABEL: func.func @invoke_throws
// CHECK: isa.invoke @throws
func.func @invoke_throws() -> !ap.int {
  %r = isa.invoke @throws() to ^normal unwind ^handler : () -> !ap.int
^normal:
  return %r : !ap.int
^handler(%e: !isa.exception):
  %z = ap.int.constant 0
  return %z : !ap.int
}

func.func private @maybe_throws(%c: i1) -> !ap.int {
  cf.cond_br %c, ^ok, ^bad
^ok:
  %z = isa.arbitrary ranges [0] : !ap.int
  return %z : !ap.int
^bad:
  %p = hw.struct_create () : !hw.struct<>
  %e = isa.exception.create @E(%p) : !hw.struct<>
  isa.throw %e
}

// A multi-block callee keeps its throw, and the unspecified values of two
// calls stay distinct.
// CHECK-LABEL: func.func @call_maybe_throws
// CHECK-NOT: call
// CHECK-COUNT-2: isa.arbitrary
// CHECK: isa.throw
func.func @call_maybe_throws(%c: i1) -> (!ap.int, !ap.int) {
  %a = func.call @maybe_throws(%c) : (i1) -> !ap.int
  %b = func.call @maybe_throws(%c) : (i1) -> !ap.int
  return %a, %b : !ap.int, !ap.int
}
