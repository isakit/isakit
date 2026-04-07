// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// CHECK: asl.func @LetBinding
// CHECK:   asl.return %arg0 : !asl.bits<32>
func LetBinding(x : bits(32)) => bits(32)
begin
  let y = x;
  return y;
end;

// CHECK: asl.func @VarReassign
// CHECK:   asl.const.int 1
// CHECK:   asl.return %{{.*}} : !asl.int
func VarReassign(x : integer) => integer
begin
  var y : integer = x;
  y = 1;
  return y;
end;
