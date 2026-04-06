// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
var global_var: integer = 0;

func side_effecting() => integer
begin
  global_var = global_var + 1;
  return global_var;
end;

func main () => integer
begin
  var x: bits(64);
  let y = x[side_effecting()];

  return 0;
end;
