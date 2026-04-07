// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

type Inner of record { a : bits(8), b : bits(8) };
type MyRec of record { x : bits(32), y : bits(16) };
type Nested of record { inner : Inner, flag : bits(1) };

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

// Nested field access: r.inner.a
// CHECK-LABEL: func.func private @NestedGet
// CHECK:   asl.get_field "inner"
// CHECK:   asl.get_field "a"
func NestedGet(r : Nested) => bits(8)
begin
  return r.inner.a;
end;

// Nested field assignment: r.inner.b = v
// CHECK-LABEL: func.func private @NestedSet
// CHECK:   asl.get_field "inner"
// CHECK:   asl.set_field "b"
// CHECK:   asl.set_field "inner"
func NestedSet(r : Nested, v : bits(8)) => Nested
begin
  var s = r;
  s.inner.b = v;
  return s;
end;

// Conditional expression with field access on a branch.
// CHECK-LABEL: func.func private @CondField
// CHECK:   scf.if
// CHECK:     asl.get_field "x"
// CHECK:     scf.yield
func CondField(r : MyRec, cond : boolean) => bits(32)
begin
  return if cond then r.x else '00000000000000000000000000000000';
end;
