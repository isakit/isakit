// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: not %aslref %s 2>&1 | FileCheck %s
// RUN: not isakit-run %t.mlir 2>&1 | FileCheck %s
// REQUIRES: aslref

// The recursion limit of main counts main itself.
// CHECK-NOT: in main
// CHECK: ASL Dynamic error (DE_LE)
func main() => integer recurselimit 0
begin
  println "in main";
  return 0;
end;
