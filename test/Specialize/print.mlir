// RUN: isakit-run %s | FileCheck %s

// Values print as the reference interpreter prints them.
// CHECK:      -12
// CHECK-NEXT: 0x
// CHECK-NEXT: 0x5
// CHECK-NEXT: 0xa
// CHECK-NEXT: 0x1f
// CHECK-NEXT: 0x1ff
// CHECK-NEXT: 0x1abc
// CHECK-NEXT: 3/4
// CHECK-NEXT: -2
// CHECK-NEXT: TRUE FALSE
// CHECK-NEXT: text
// CHECK-NEXT: Green
// CHECK-NEXT: x=0x5
func.func @main() -> !ap.int {
  %i = ap.int.constant -12
  %b0 = ap.bits.constant 0 : i0
  %b3 = ap.bits.constant 5 : i3
  %b4 = ap.bits.constant 10 : i4
  %b5 = ap.bits.constant 31 : i5
  %b9 = ap.bits.constant 511 : i9
  %b13 = ap.bits.constant 6844 : i13
  %r = ap.real.constant 3/4
  %r2 = ap.real.constant -2
  %t = arith.constant true
  %f = arith.constant false
  %s = isa.string.constant "text"
  %e = isa.enum.constant "Green" : !isa.enum<"Color", ["Red", "Green"]>
  isa.print newline(%i : !ap.int)
  isa.print newline(%b0 : !ap.bits)
  isa.print newline(%b3 : !ap.bits)
  isa.print newline(%b4 : !ap.bits)
  isa.print newline(%b5 : !ap.bits)
  isa.print newline(%b9 : !ap.bits)
  isa.print newline(%b13 : !ap.bits)
  isa.print newline(%r : !ap.real)
  isa.print newline(%r2 : !ap.real)
  isa.print(%t : i1)
  %space = isa.string.constant " "
  isa.print newline(%space, %f : !isa.string, i1)
  isa.print newline(%s : !isa.string)
  isa.print newline(%e : !isa.enum<"Color", ["Red", "Green"]>)
  %prefix = isa.string.constant "x="
  %text = isa.to_string %b3 : !ap.bits
  %line = isa.string.concat %prefix, %text
  isa.print newline(%line : !isa.string)
  %zero = ap.int.constant 0
  return %zero : !ap.int
}
