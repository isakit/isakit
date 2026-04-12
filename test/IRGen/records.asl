// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

type Point of record { x: integer, y: integer };

func RecordCreate() => Point
begin
  return Point { x = 1, y = 2 };
end;

func FieldRead(p: Point) => integer
begin
  return p.x;
end;

func FieldAssign(p: Point, v: integer) => Point
begin
  var r: Point = p;
  r.x = v;
  return r;
end;

func TupleCreate(a: integer, b: boolean) => (integer, boolean)
begin
  return (a, b);
end;

func TupleAccess(t: (integer, boolean)) => integer
begin
  return t.item0;
end;

func TupleDestructLet(t: (integer, boolean)) => integer
begin
  let (a, b) = t;
  return a;
end;

func TupleDestructVar(t: (integer, boolean)) => integer
begin
  var (a, -) = t;
  return a;
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @TupleDestructVar
// CHECK: hw.struct_extract
// CHECK: var.local "a"

// CHECK-LABEL: func.func private @TupleDestructLet
// CHECK: hw.struct_extract %{{.*}}["0"]
// CHECK: hw.struct_extract %{{.*}}["1"]

// CHECK-LABEL: func.func private @TupleAccess
// CHECK: hw.struct_extract %{{.*}}["0"]

// CHECK-LABEL: func.func private @TupleCreate
// CHECK: hw.struct_create

// CHECK-LABEL: func.func private @FieldAssign
// CHECK: var.local "r"
// CHECK: var.local.read
// CHECK: hw.struct_inject %{{.*}}["x"]
// CHECK: var.local.write

// CHECK-LABEL: func.func private @FieldRead
// CHECK: hw.struct_extract %{{.*}}["x"]

// CHECK-LABEL: func.func private @RecordCreate
// CHECK: ap.constant 1
// CHECK: ap.constant 2
// CHECK: hw.struct_create
