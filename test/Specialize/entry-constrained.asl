// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: not %aslref %s 2>&1 | FileCheck %s
// RUN: not isakit-run %t.mlir 2>&1 | FileCheck %s
// REQUIRES: aslref

// A main whose return type is not written as an unconstrained integer is not
// an entry point.
// CHECK: ASL Dynamic error (DE_NEP)
type MyInt of integer;

func main() => MyInt
begin
  println "should not run";
  return 0;
end;
