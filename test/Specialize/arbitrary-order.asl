// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: not %aslref %s 2>&1 | FileCheck %s
// RUN: not isakit-run %t.mlir 2>&1 | FileCheck %s
// REQUIRES: aslref

// The components of ARBITRARY of a tuple are evaluated in order, so an empty
// component is reported before a later component fails.
// CHECK: ASL Dynamic error (DE_AET)
func F(n: integer{0..3}, m: integer{0..3}) => integer
begin
  let x = ARBITRARY : (integer{n..0}, bits(8 DIV m));
  return 0;
end;

func main() => integer
begin
  return F(1, 0);
end;
