// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack | FileCheck %s
// REQUIRES: aslref

// Records sort their fields by name.
// CHECK: var.global var @G : !ap.int
// CHECK: var.global var @Regs : !isa.array<!ap.bits>
type R of record { lo: bits(4), hi: bits(4), n: integer };

var G: integer = 7;
var Regs: array [[4]] of bits(8);

// Assignments to fields update the whole record.
// CHECK-LABEL: func.func @Fields(%arg0: !hw.struct<hi: !ap.bits, lo: !ap.bits, n: !ap.int>
// CHECK: %[[X:.*]] = var.local
// CHECK: %[[OLD:.*]] = var.load %[[X]]
// CHECK: %[[NEW:.*]] = hw.struct_inject %[[OLD]]["hi"]
// CHECK: var.store %[[NEW]], %[[X]]
// CHECK: %[[V:.*]] = ap.bits.constant 240 : i8
// CHECK: ap.bits.extract %[[V]]
// CHECK: hw.struct_inject %{{.*}}["hi"]
// CHECK: ap.bits.extract %[[V]]
// CHECK: hw.struct_inject %{{.*}}["lo"]
func Fields(r: R, v: bits(4)) => R
begin
  var x: R = r;
  x.hi = v;
  x.[hi, lo] = '11110000';
  return x;
end;

// A slice of an array element is read, updated, and written back.
// CHECK-LABEL: func.func @Elements
// CHECK: isa.assert %{{.*}}, "array index out of range"
// CHECK: isa.array.set
// CHECK: var.store
// CHECK: %[[E:.*]] = isa.array.get
// CHECK: %[[U:.*]] = ap.bits.insert %[[E]]
// CHECK: isa.array.set %{{.*}}[%{{.*}}], %[[U]]
func Elements(i: integer{0..3}, v: bits(8))
begin
  Regs[[i]] = v;
  Regs[[i]][7:4] = '1010';
end;

// Destructuring assigns the fields of a tuple, skipping discarded ones.
// CHECK-LABEL: func.func @Swap
// CHECK: %[[T:.*]] = hw.struct_create
// CHECK: hw.struct_extract %[[T]]["0"]
// CHECK: hw.struct_extract %[[T]]["1"]
// CHECK: %[[U:.*]] = hw.struct_create
// CHECK-NOT: hw.struct_extract %[[U]]["0"]
// CHECK: hw.struct_extract %[[U]]["1"]
// CHECK: var.global.ref @G
func Swap(a: integer, b: integer) => integer
begin
  var x: integer = a;
  var y: integer = b;
  (x, y) = (y, x);
  (-, x) = (y, 3);
  G = G + x;
  return x - y;
end;
