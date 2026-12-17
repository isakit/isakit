// RUN: isakit-opt %s --canonicalize --cse | FileCheck %s

isa.exception_type @A : !hw.struct<>
isa.exception_type @B : !hw.struct<>

// CHECK-LABEL: func.func @strings
// CHECK-DAG: %[[S:.*]] = isa.string.constant "ab"
// CHECK-DAG: %[[T:.*]] = arith.constant true
// CHECK: return %[[S]], %[[T]]
func.func @strings() -> (!isa.string, i1) {
  %a = isa.string.constant "a"
  %b = isa.string.constant "b"
  %c = isa.string.concat %a, %b
  %d = isa.string.constant "ab"
  %e = isa.string.eq %c, %d
  return %c, %e : !isa.string, i1
}

// CHECK-LABEL: func.func @enums
// CHECK-DAG: %[[F:.*]] = arith.constant false
// CHECK-DAG: %[[I:.*]] = ap.int.constant 2
// CHECK-DAG: %[[S:.*]] = isa.string.constant "Blue"
// CHECK: return %[[F]], %[[I]], %[[S]]
func.func @enums() -> (i1, !ap.int, !isa.string) {
  %r = isa.enum.constant "Red" : !isa.enum<"C", ["Red", "Green", "Blue"]>
  %b = isa.enum.constant "Blue" : !isa.enum<"C", ["Red", "Green", "Blue"]>
  %eq = isa.enum.eq %r, %b : !isa.enum<"C", ["Red", "Green", "Blue"]>
  %i = isa.enum.index %b : !isa.enum<"C", ["Red", "Green", "Blue"]>
  %s = isa.to_string %b : !isa.enum<"C", ["Red", "Green", "Blue"]>
  return %eq, %i, %s : i1, !ap.int, !isa.string
}

// CHECK-LABEL: func.func @arrays
// CHECK-SAME: (%[[I:.*]]: !ap.int, %[[V:.*]]: !ap.int, %[[W:.*]]: !ap.int)
// CHECK: %[[N:.*]] = ap.int.constant 4
// CHECK: return %[[V]], %[[W]], %[[N]]
func.func @arrays(%i: !ap.int, %v: !ap.int, %w: !ap.int) -> (!ap.int, !ap.int, !ap.int) {
  %n = ap.int.constant 4
  %a = isa.array.fill %n, %v : !isa.array<!ap.int>
  %x = isa.array.get %a[%i] : !isa.array<!ap.int>
  %b = isa.array.set %a[%i], %w : !isa.array<!ap.int>
  %y = isa.array.get %b[%i] : !isa.array<!ap.int>
  %l = isa.array.length %b : !isa.array<!ap.int>
  return %x, %y, %l : !ap.int, !ap.int, !ap.int
}

// CHECK-LABEL: func.func @exceptions
// CHECK-DAG: %[[T:.*]] = arith.constant true
// CHECK-DAG: %[[F:.*]] = arith.constant false
// CHECK-DAG: %[[P:.*]] = hw.aggregate_constant [] : !hw.struct<>
// CHECK: return %[[T]], %[[F]], %[[P]]
func.func @exceptions() -> (i1, i1, !hw.struct<>) {
  %p = hw.struct_create () : !hw.struct<>
  %e = isa.exception.create @A(%p) : !hw.struct<>
  %a = isa.exception.is %e, @A
  %b = isa.exception.is %e, @B
  %q = isa.exception.payload %e, @A : !hw.struct<>
  return %a, %b, %q : i1, i1, !hw.struct<>
}

// CHECK-LABEL: func.func @asserts
// CHECK-NOT: isa.assert %{{.*}}, "always"
// CHECK: isa.assert %{{.*}}, "sometimes"
func.func @asserts(%c: i1) {
  %t = arith.constant true
  isa.assert %t, "always" DAF
  isa.assert %c, "sometimes" DAF
  return
}

// Unused arbitrary values are removed, but distinct ones are never merged.
// CHECK-LABEL: func.func @arbitrary
// CHECK-COUNT-2: isa.arbitrary
// CHECK-NOT: isa.arbitrary
func.func @arbitrary() -> (!ap.int, !ap.int) {
  %unused = isa.arbitrary ranges [0] : !ap.int
  %a = isa.arbitrary ranges [0] : !ap.int
  %b = isa.arbitrary ranges [0] : !ap.int
  return %a, %b : !ap.int, !ap.int
}

// Assertions and prints survive simplification even when identical.
// CHECK-LABEL: func.func @effects
// CHECK-COUNT-2: isa.assert
// CHECK-COUNT-2: isa.print
func.func @effects(%c: i1, %x: !ap.int) {
  isa.assert %c, "same" DAF
  isa.assert %c, "same" DAF
  isa.print (%x : !ap.int)
  isa.print (%x : !ap.int)
  return
}

// The shape of an unspecified value gives its width and length.
// CHECK-LABEL: func.func @arbitrary_shape
// CHECK-SAME: (%[[W:.*]]: !ap.int, %[[N:.*]]: !ap.int)
// CHECK: return %[[W]], %[[N]]
func.func @arbitrary_shape(%w: !ap.int, %n: !ap.int) -> (!ap.int, !ap.int) {
  %b = isa.arbitrary(%w) : !ap.bits
  %a = isa.arbitrary(%n) ranges [0] : !isa.array<!ap.int>
  %bw = ap.bits.width %b
  %al = isa.array.length %a : !isa.array<!ap.int>
  return %bw, %al : !ap.int, !ap.int
}
