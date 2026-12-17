// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: %aslref %s | FileCheck %s
// RUN: isakit-run %t.mlir | FileCheck %s
// REQUIRES: aslref

// Only the overload of main without arguments returning an integer runs.
// CHECK: correct main
func main(x: integer) => integer
begin
  println "wrong main";
  return 1;
end;

func main() => integer
begin
  println "correct main";
  return 0;
end;
