// RUN: isakit-opt %s | isakit-opt | FileCheck %s

// CHECK: isa.exception_type @Abort : !hw.struct<code: !ap.int>
isa.exception_type @Abort : !hw.struct<code: !ap.int>
// CHECK: isa.exception_type private @Empty : !hw.struct<>
isa.exception_type private @Empty : !hw.struct<>

// CHECK-LABEL: func.func @errors
func.func @errors(%c: i1, %x: !ap.int) {
  // CHECK: isa.assert %{{.*}}, "message" DAF
  isa.assert %c, "message" DAF
  // CHECK: isa.arbitrary(%{{.*}}) : !ap.bits
  %a = isa.arbitrary(%x) : !ap.bits
  // CHECK: isa.arbitrary(%{{.*}}, %{{.*}}, %{{.*}}) ranges [1, 0] : !isa.array<!hw.struct<a: !ap.int, b: !ap.int>>
  %b = isa.arbitrary(%x, %x, %x) ranges [1, 0] : !isa.array<!hw.struct<a: !ap.int, b: !ap.int>>
  // CHECK: isa.print newline(%{{.*}}, %{{.*}} : !ap.int, !ap.bits)
  isa.print newline (%x, %a : !ap.int, !ap.bits)
  // CHECK: isa.print debug()
  isa.print debug ()
  // CHECK: isa.print()
  isa.print ()
  // CHECK: isa.unreachable "never" UNR
  isa.unreachable "never" UNR
}

// CHECK-LABEL: func.func @strings_and_enums
func.func @strings_and_enums(%x: !ap.int, %e: !isa.enum<"Color", ["Red", "Green"]>) -> i1 {
  // CHECK: isa.string.constant "text"
  %s = isa.string.constant "text"
  // CHECK: isa.to_string %{{.*}} : !ap.int
  %t = isa.to_string %x : !ap.int
  // CHECK: isa.string.concat
  %u = isa.string.concat %s, %t
  // CHECK: isa.string.eq
  %v = isa.string.eq %u, %s
  // CHECK: isa.enum.constant "Green" : !isa.enum<"Color", ["Red", "Green"]>
  %g = isa.enum.constant "Green" : !isa.enum<"Color", ["Red", "Green"]>
  // CHECK: isa.enum.eq %{{.*}}, %{{.*}} : !isa.enum<"Color", ["Red", "Green"]>
  %w = isa.enum.eq %g, %e : !isa.enum<"Color", ["Red", "Green"]>
  // CHECK: isa.enum.index %{{.*}} : !isa.enum<"Color", ["Red", "Green"]>
  %i = isa.enum.index %e : !isa.enum<"Color", ["Red", "Green"]>
  %r = arith.andi %v, %w : i1
  return %r : i1
}

// CHECK-LABEL: func.func @arrays
func.func @arrays(%n: !ap.int, %i: !ap.int, %v: !ap.bits) -> !ap.bits {
  // CHECK: isa.array.fill %{{.*}}, %{{.*}} : !isa.array<!ap.bits>
  %a = isa.array.fill %n, %v : !isa.array<!ap.bits>
  // CHECK: isa.array.set %{{.*}}[%{{.*}}], %{{.*}} : !isa.array<!ap.bits>
  %b = isa.array.set %a[%i], %v : !isa.array<!ap.bits>
  // CHECK: isa.array.assume_length %{{.*}}, %{{.*}} : !isa.array<!ap.bits>
  %c = isa.array.assume_length %b, %n : !isa.array<!ap.bits>
  // CHECK: isa.array.length %{{.*}} : !isa.array<!ap.bits>
  %l = isa.array.length %c : !isa.array<!ap.bits>
  // CHECK: isa.array.get %{{.*}}[%{{.*}}] : !isa.array<!ap.bits>
  %r = isa.array.get %c[%l] : !isa.array<!ap.bits>
  return %r : !ap.bits
}

func.func private @may_throw(%x: !ap.int) -> !ap.int

// CHECK-LABEL: func.func @exceptions
func.func @exceptions(%x: !ap.int) -> !ap.int {
  // CHECK: %[[R:.*]] = isa.invoke @may_throw(%{{.*}}) to ^[[N:.*]] unwind ^[[H:.*]] : (!ap.int) -> !ap.int
  %r = isa.invoke @may_throw(%x) to ^normal unwind ^handler : (!ap.int) -> !ap.int
^normal:
  return %r : !ap.int
// CHECK: ^[[H]](%[[E:.*]]: !isa.exception):
^handler(%e: !isa.exception):
  // CHECK: isa.exception.is %[[E]], @Abort
  %is = isa.exception.is %e, @Abort
  cf.cond_br %is, ^caught, ^rethrow
^caught:
  // CHECK: isa.exception.payload %[[E]], @Abort : !hw.struct<code: !ap.int>
  %p = isa.exception.payload %e, @Abort : !hw.struct<code: !ap.int>
  %code = hw.struct_extract %p["code"] : !hw.struct<code: !ap.int>
  return %code : !ap.int
^rethrow:
  // CHECK: isa.throw %[[E]]
  isa.throw %e
}

// CHECK-LABEL: func.func @create
func.func @create(%x: !ap.int) {
  %p = hw.struct_create (%x) : !hw.struct<code: !ap.int>
  // CHECK: isa.exception.create @Abort(%{{.*}}) : !hw.struct<code: !ap.int>
  %e = isa.exception.create @Abort(%p) : !hw.struct<code: !ap.int>
  isa.throw %e
}

// CHECK-LABEL: func.func @bitvectors
func.func @bitvectors(%a: i64, %b: i8) -> i72 {
  // CHECK: isa.clmul %{{.*}}, %{{.*}} : (i64, i8) -> i72
  %p = isa.clmul %a, %b : (i64, i8) -> i72
  return %p : i72
}
