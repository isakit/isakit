// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

type MyRec of record { x : bits(32), y : bits(16) };

var _G : MyRec;

// CHECK-LABEL: func.func private @MakeRec
// CHECK:   asl.record "MyRec" {x = %{{.*}}, y = %{{.*}}}
func MakeRec(a : bits(32), b : bits(16)) => MyRec
begin
  return MyRec { x = a, y = b };
end;

// CHECK-LABEL: func.func private @GetField
// CHECK:   asl.get_field "x"
func GetField(r : MyRec) => bits(32)
begin
  return r.x;
end;

// CHECK-LABEL: func.func private @SetField
// CHECK:   asl.set_field "y"
func SetField(r : MyRec, v : bits(16)) => MyRec
begin
  var s = r;
  s.y = v;
  return s;
end;

// CHECK-LABEL: func.func private @GlobalField
// CHECK:   asl.read_global "_G"
// CHECK:   asl.get_field "x"
func GlobalField() => bits(32)
begin
  return _G.x;
end;

// CHECK-LABEL: func.func private @SetGlobalField
// CHECK:   asl.read_global "_G"
// CHECK:   asl.set_field "y"
// CHECK:   asl.write_global "_G"
func SetGlobalField(v : bits(16))
begin
  _G.y = v;
end;
