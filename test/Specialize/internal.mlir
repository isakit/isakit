// RUN: not isakit-run %s 2>&1 | FileCheck %s
// RUN: isakit-run --no-check-facts %s | FileCheck %s --check-prefix=UNCHECKED

// A violated fact indicates a bug in the importer and stops the program.
// CHECK: internal error: violated fact in ap.int.assume
// UNCHECKED: 7
func.func @main() -> !ap.int {
  %seven = ap.int.constant 7
  %zero = ap.int.constant 0
  %five = ap.int.constant 5
  %x = ap.int.assume %seven in [%zero to %five]
  isa.print newline(%x : !ap.int)
  return %zero : !ap.int
}
