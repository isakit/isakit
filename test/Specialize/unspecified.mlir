// RUN: not isakit-run %s 2>&1 | FileCheck %s

// An unspecified value may flow through operations and be discarded by a
// select, but observing it is an internal error.
// CHECK:      3
// CHECK-NEXT: internal error: unspecified value observed by a print
func.func @main() -> !ap.int {
  %three = ap.int.constant 3
  %zero = ap.int.constant 0
  %q = ap.int.fdiv %three, %zero
  %r = ap.int.add %q, %three
  %false = arith.constant false
  %s = arith.select %false, %r, %three : !ap.int
  isa.print newline(%s : !ap.int)
  isa.print newline(%r : !ap.int)
  return %zero : !ap.int
}
