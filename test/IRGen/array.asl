// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

var _R : array [[4]] of bits(32);

// CHECK: sym_name = "ReadArr"
// CHECK:   asl.read_global
// CHECK:   asl.array_get
func ReadArr(i : integer) => bits(32)
begin
  return _R[[i]];
end;

// CHECK: sym_name = "WriteArr"
// CHECK:   asl.read_global
// CHECK:   asl.array_set
// CHECK:   asl.write_global
func WriteArr(i : integer, v : bits(32))
begin
  _R[[i]] = v;
end;
