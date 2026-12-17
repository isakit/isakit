// RUN: not isakit-run %s 2>&1 | FileCheck %s

// Every element of an array owns the storage of a wide bitvector, so a large
// array of them stops with a resource error before it is allocated.
// CHECK: resource limit: an array exceeds the bit limit
func.func @main() -> !ap.int {
  %n = ap.int.constant 1048576
  %w = ap.int.constant 65536
  %zero = ap.int.constant 0
  %bits = ap.int.extract %zero, %zero, %w
  %a = isa.array.fill %n, %bits : !isa.array<!ap.bits>
  %l = isa.array.length %a : !isa.array<!ap.bits>
  return %l : !ap.int
}
