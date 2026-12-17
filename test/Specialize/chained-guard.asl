// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-opt %t.mlir --inline --mem2reg --canonicalize --cse -o %t.opt.mlir
// RUN: %aslref %s 2>/dev/null | FileCheck %s
// RUN: isakit-run %t.mlir | FileCheck %s
// RUN: isakit-run %t.opt.mlir | FileCheck %s
// REQUIRES: aslref

// A precondition of a fact or of a later ARBITRARY constraint may depend on
// an earlier one, and neither raises an error.
// CHECK:      5
// CHECK-NEXT: 1
config N : integer{0..10} = 1;

func Fact(n: integer{0..10}, m: integer{0..10})
begin
  let x : integer{0..10, m DIV (n - 1)} = 5;
  println(x);
end;

func Arbitrary(n: integer{0..10}, m: integer{0..10})
begin
  let x = ARBITRARY : integer{n..m, m DIV (n - 1)};
  println(x);
end;

func main() => integer
begin
  Fact(N, 3);
  Arbitrary(N, 3);
  return 0;
end;
