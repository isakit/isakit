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

// The result of a call that is a tuple is rebuilt from its elements with the
// facts of their types. A tuple without facts is the result of the call.
// CHECK-LABEL: func.func @Parts
// CHECK: %[[PARTS:.*]] = call @Split(%[[N:.*]], %{{.*}}) :
// CHECK-NEXT: %[[HIGH:.*]] = hw.struct_extract %[[PARTS]]["0"]
// CHECK: %[[WIDE:.*]] = ap.bits.assume_width %[[HIGH]], %{{.*}}
// CHECK-NEXT: %[[FLAG:.*]] = hw.struct_extract %[[PARTS]]["1"]
// CHECK-NEXT: %[[COUNT:.*]] = hw.struct_extract %[[PARTS]]["2"]
// CHECK: %[[SMALL:.*]] = ap.int.assume %[[COUNT]] in [%{{.*}} to %{{.*}}]
// CHECK-NEXT: hw.struct_create (%[[WIDE]], %[[FLAG]], %[[SMALL]])
// CHECK: %[[PLAIN:.*]] = call @Plain(
// CHECK-NOT: hw.struct_create
// CHECK: hw.struct_extract %[[PLAIN]]["0"]
// CHECK-NOT: hw.struct_create
// CHECK: return
func Split{N}(x: bits(N)) => (bits(N), boolean, integer{0..3})
begin
  return (x, TRUE, 2);
end;

func Plain(n: integer) => (integer, boolean)
begin
  return (n, FALSE);
end;

func Parts(x: bits(8)) => integer
begin
  var y: bits(8);
  var b: boolean;
  var n: integer;
  (y, b, n) = Split{8}(x);
  (n, b) = Plain(n);
  return n;
end;
