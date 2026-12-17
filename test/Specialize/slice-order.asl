// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: not %aslref %s 2>&1 | FileCheck %s
// RUN: not isakit-run %t.mlir 2>&1 | FileCheck %s
// REQUIRES: aslref

// Every bound of a multi-slice read is evaluated before any slice is checked.
// CHECK: ASL Dynamic error (DE_BO)
func F(x: bits(8), i: integer{0..9}, d: integer{0..2}) => bits(2)
begin
  return x[i, 8 DIV d];
end;

func main() => integer
begin
  println(F(Zeros{8}, 9, 0));
  return 0;
end;
