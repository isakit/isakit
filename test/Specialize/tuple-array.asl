// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: %aslref %s | FileCheck %s
// RUN: isakit-run %t.mlir | FileCheck %s
// REQUIRES: aslref

// The length of an array that a call returns in a tuple is that of the callee,
// also when the caller has a variable with the name of the parameter of the
// callee.
// CHECK: TRUE
func Bytes{N : integer{1..8}}(x : bits(N)) => (array[[N]] of bits(8), boolean)
begin
  var bytes : array[[N]] of bits(8);
  return (bytes, TRUE);
end;

func main() => integer
begin
  let N = 2;
  var flag : boolean;
  (-, flag) = Bytes{4}('0000');
  println(flag);
  return 0;
end;
