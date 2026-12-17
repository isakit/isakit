// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-opt %t.mlir --inline --mem2reg --canonicalize --cse -o %t.opt.mlir
// RUN: %aslref %s | FileCheck %s
// RUN: isakit-run %t.mlir | FileCheck %s
// RUN: isakit-run %t.opt.mlir | FileCheck %s
// REQUIRES: aslref

// A slice assignment checks only its target slices, so a zero-width slice may
// take the top of the right side.
// CHECK:      0xa5
// CHECK-NEXT: 0xaf
func F(n: integer{0..4})
begin
  var y : bits(8) = '1010 0101';
  y[0+:n] = Zeros{n};
  println(y);
  y[0+:n, 3:0] = Zeros{n} :: '1111';
  println(y);
end;

func main() => integer
begin
  F(0);
  return 0;
end;
