// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: not %aslref %s 2>&1 | FileCheck %s
// RUN: not isakit-run %t.mlir 2>&1 | FileCheck %s
// REQUIRES: aslref

// A recursion limit given by a global reads its value.
// CHECK: 3
// CHECK: ASL Dynamic error (DE_LE)
config Depth : integer{1..8} = 3;

func Count(n: integer) => integer recurselimit Depth
begin
  return if n <= 1 then 1 else 1 + Count(n - 1);
end;

func main() => integer
begin
  println(Count(3));
  println(Count(4));
  return 0;
end;
