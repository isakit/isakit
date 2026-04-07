// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// CHECK: func.func private @LetBinding
// CHECK:   return %arg0 : !asl.bits<32>
func LetBinding(x : bits(32)) => bits(32)
begin
  let y = x;
  return y;
end;

// CHECK: func.func private @VarReassign
// CHECK:   asl.const.int 1
// CHECK:   return %{{.*}} : !asl.int
func VarReassign(x : integer) => integer
begin
  var y : integer = x;
  y = 1;
  return y;
end;
