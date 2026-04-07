// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

var _PC : bits(32);

// CHECK: sym_name = "ReadPC"
// CHECK: asl.read_global
// CHECK-SAME: "_PC"
func ReadPC() => bits(32)
begin
  return _PC;
end;

// CHECK: sym_name = "WritePC"
// CHECK: asl.write_global
// CHECK-SAME: "_PC"
func WritePC(v : bits(32))
begin
  _PC = v;
end;
