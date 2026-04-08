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

// Inline collection on a global variable.
var STATE : collection { N : bits(1), Z : bits(1), C : bits(1), V : bits(1) };

// CHECK-LABEL: func.func private @ReadCollField
// CHECK:   asl.read_global "STATE"
// CHECK:   asl.get_field "N"
func ReadCollField() => bits(1)
begin
  return STATE.N;
end;

// CHECK-LABEL: func.func private @WriteCollField
// CHECK:   asl.read_global "STATE"
// CHECK:   asl.set_field "C"
// CHECK:   asl.write_global "STATE"
func WriteCollField(v : bits(1))
begin
  STATE.C = v;
end;

// Multi-field collection access: STATE.[N,Z]
// CHECK-LABEL: func.func private @MultiFieldRead
// CHECK:   asl.read_global "STATE"
// CHECK:   asl.get_field "N"
// CHECK:   asl.get_field "Z"
// CHECK:   asl.concat
func MultiFieldRead() => bits(2)
begin
  return STATE.[N,Z];
end;

// Multi-field collection write: STATE.[C,V] = val
// CHECK-LABEL: func.func private @MultiFieldWrite
// CHECK:   asl.read_global "STATE"
// CHECK:   asl.slice_width
// CHECK:   asl.set_field "V"
// CHECK:   asl.slice_width
// CHECK:   asl.set_field "C"
// CHECK:   asl.write_global "STATE"
func MultiFieldWrite(v : bits(2))
begin
  STATE.[C,V] = v;
end;
