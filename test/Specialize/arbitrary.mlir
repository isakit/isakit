// RUN: isakit-run %s | FileCheck %s
// RUN: isakit-run --seed=7 %s | FileCheck %s --check-prefix=RANDOM

// By default ARBITRARY makes the choice of the reference interpreter: the
// low bound of the first range with values, zeros, FALSE, and the first label.
// CHECK:      5
// CHECK-NEXT: 0
// CHECK-NEXT: 0x00
// CHECK-NEXT: FALSE
// CHECK-NEXT: Red
// CHECK-NEXT: 3 0x0 3 0x0
// With a seed the choice is random within the shape.
// RANDOM:      {{[5-9]}}
func.func @main() -> !ap.int {
  %one = ap.int.constant 1
  %zero = ap.int.constant 0
  %five = ap.int.constant 5
  %nine = ap.int.constant 9
  %eight = ap.int.constant 8
  %two = ap.int.constant 2
  %three = ap.int.constant 3
  %i = isa.arbitrary(%one, %zero, %five, %nine) ranges [2] : !ap.int
  %u = isa.arbitrary ranges [0] : !ap.int
  %b = isa.arbitrary(%eight) : !ap.bits
  %c = isa.arbitrary : i1
  %e = isa.arbitrary : !isa.enum<"Color", ["Red", "Green"]>
  %a = isa.arbitrary(%two, %three, %three, %one) ranges [1] : !isa.array<!hw.struct<n: !ap.int, x: !ap.bits>>
  isa.print newline(%i : !ap.int)
  isa.print newline(%u : !ap.int)
  isa.print newline(%b : !ap.bits)
  isa.print newline(%c : i1)
  isa.print newline(%e : !isa.enum<"Color", ["Red", "Green"]>)
  %first = isa.array.get %a[%zero] : !isa.array<!hw.struct<n: !ap.int, x: !ap.bits>>
  %second = isa.array.get %a[%one] : !isa.array<!hw.struct<n: !ap.int, x: !ap.bits>>
  %n0 = hw.struct_extract %first["n"] : !hw.struct<n: !ap.int, x: !ap.bits>
  %x0 = hw.struct_extract %first["x"] : !hw.struct<n: !ap.int, x: !ap.bits>
  %n1 = hw.struct_extract %second["n"] : !hw.struct<n: !ap.int, x: !ap.bits>
  %x1 = hw.struct_extract %second["x"] : !hw.struct<n: !ap.int, x: !ap.bits>
  %space = isa.string.constant " "
  isa.print newline(%n0, %space, %x0, %space, %n1, %space, %x1 : !ap.int, !isa.string, !ap.bits, !isa.string, !ap.int, !isa.string, !ap.bits)
  return %zero : !ap.int
}
