// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

var _R : array [[4]] of bits(32);

// CHECK-LABEL: func.func private @ReadArr
// CHECK:   asl.read_global "_R"
// CHECK:   asl.array_get
func ReadArr(i : integer) => bits(32)
begin
  return _R[[i]];
end;

// CHECK-LABEL: func.func private @WriteArr
// CHECK:   asl.read_global "_R"
// CHECK:   asl.array_set
// CHECK:   asl.write_global "_R"
func WriteArr(i : integer, v : bits(32))
begin
  _R[[i]] = v;
end;
