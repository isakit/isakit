// RUN: not isakit-run %s 2>&1 | FileCheck %s

// Output before a dynamic error is kept, and the error carries its code.
// CHECK: before
// CHECK: assert.mlir:{{[0-9]+}}:{{[0-9]+}}: ASL Dynamic error (DE_TAF): type assertion failed
// CHECK-NOT: after
func.func @main() -> !ap.int {
  %before = isa.string.constant "before"
  %after = isa.string.constant "after"
  %false = arith.constant false
  isa.print newline(%before : !isa.string)
  isa.assert %false, "type assertion failed" TAF
  isa.print newline(%after : !isa.string)
  %zero = ap.int.constant 0
  return %zero : !ap.int
}
