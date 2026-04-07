// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

var _PC : bits(32);

// CHECK-LABEL: func.func private @ReadPC
// CHECK:   asl.read_global "_PC" : !asl.bits<32>
func ReadPC() => bits(32)
begin
  return _PC;
end;

// CHECK-LABEL: func.func private @WritePC
// CHECK:   asl.write_global "_PC", %arg0 : !asl.bits<32>
func WritePC(v : bits(32))
begin
  _PC = v;
end;
