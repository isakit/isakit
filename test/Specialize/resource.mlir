// RUN: not isakit-run --max-steps=1000 %s 2>&1 | FileCheck %s

// A program that runs past the operation budget stops with a resource error.
// CHECK: resource limit: the operation budget is exhausted
func.func @main() -> !ap.int {
  cf.br ^loop
^loop:
  cf.br ^loop
}
