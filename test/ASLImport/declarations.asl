// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack | FileCheck %s
// REQUIRES: aslref

// Globals keep their ASL kind and compute their initial value.
// CHECK-DAG: var.global constant @Width : !ap.int
// CHECK-DAG: var.global var @Table : !isa.array<!ap.int>
// CHECK-DAG: var.global let @Origin : !hw.struct<x: !ap.int, y: !ap.int>
// CHECK-DAG: var.global config @Mode : !isa.enum<"Color", ["Red", "Green", "Blue"]>
// CHECK-DAG: isa.array.fill
type Color of enumeration { Red, Green, Blue };
type Point of record { y: integer, x: integer };

constant Width: integer{16} = 16;
config Mode: Color = Green;
let Origin: Point = Point { x = 0, y = 0 };
var Table: array [[3]] of integer;

// Tuples are structures with numbered fields.
// CHECK-LABEL: func.func @Make
// CHECK-SAME: -> !hw.struct<"0": !hw.struct<x: !ap.int, y: !ap.int>, "1": !isa.enum<"Color", ["Red", "Green", "Blue"]>>
func Make(c: Color) => (Point, Color)
begin
  return (Origin, c);
end;

// CHECK-LABEL: func.func @Wide(%arg0: !ap.int {isa.name = "N", isa.parameter}, %arg1: !ap.bits {isa.name = "x"})
// CHECK-SAME: attributes {isa.qualifier = "pure"}
// CHECK: ap.bits.assume_width %arg1, %arg0
// CHECK: call @Zeros
pure func Wide{N}(x: bits(N)) => bits(N + Width)
begin
  return x :: Zeros{Width};
end;

// CHECK-LABEL: func.func @Read
// CHECK-SAME: attributes {isa.qualifier = "readonly"}
// CHECK: isa.array.assume_length
// CHECK: isa.array.get
// CHECK: ap.int.assume
readonly func Read() => integer{0..15}
begin
  return Table[[0]] as integer{0..15};
end;

// CHECK-LABEL: func.func @Arbitrary
// CHECK: %[[W:.*]] = ap.int.constant 16
// CHECK: isa.assert %{{.*}}, "ARBITRARY of an empty type" AET
// CHECK: isa.arbitrary(%[[W]]) : !ap.bits
func Arbitrary() => bits(Width)
begin
  return ARBITRARY: bits(Width);
end;
