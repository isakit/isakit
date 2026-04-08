// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// CHECK: func.func private @Range
// CHECK:   asl.slice_width {{.*}} : !asl.bits<32> -> !asl.bits<7>
func Range(x : bits(32)) => bits(7)
begin
  return x[6:0];
end;

// CHECK: func.func private @SingleBit
// CHECK:   asl.slice_width {{.*}} : !asl.bits<32> -> !asl.bits<1>
func SingleBit(x : bits(32)) => bits(1)
begin
  return x[31];
end;

// CHECK: func.func private @WidthSlice
// CHECK:   asl.slice_width {{.*}} : !asl.bits<32> -> !asl.bits<8>
func WidthSlice(x : bits(32)) => bits(8)
begin
  return x[0 +: 8];
end;

// Slice assignment: x[7:0] = val (lowered to set_slice_width).
// CHECK-LABEL: func.func private @SetSliceRange
// CHECK:   asl.set_slice_width
func SetSliceRange(x : bits(32), v : bits(8)) => bits(32)
begin
  var r : bits(32) = x;
  r[7:0] = v;
  return r;
end;

// Slice assignment: x[i +: 8] = val.
// CHECK-LABEL: func.func private @SetSliceWidth
// CHECK:   asl.set_slice_width
func SetSliceWidth(x : bits(32), v : bits(8), i : integer) => bits(32)
begin
  var r : bits(32) = x;
  r[i +: 8] = v;
  return r;
end;

// Single bit assignment: x[i] = b.
// CHECK-LABEL: func.func private @SetBit
// CHECK:   asl.set_slice_width
func SetBit(x : bits(32), b : bits(1), i : integer) => bits(32)
begin
  var r : bits(32) = x;
  r[i] = b;
  return r;
end;

// Elem slice assignment: x[i *: 8] = val (desugared to x[i*8 +: 8]).
// CHECK-LABEL: func.func private @SetSliceElem
// CHECK:   asl.mul_int
// CHECK:   asl.set_slice_width
func SetSliceElem(x : bits(32), v : bits(8), i : integer) => bits(32)
begin
  var r : bits(32) = x;
  r[i *: 8] = v;
  return r;
end;

// Slicing an integer inserts a cvt_int_bits conversion.
// CHECK-LABEL: func.func private @IntSlice
// CHECK:   asl.cvt_int_bits {{.*}} : !asl.int -> !asl.bits<8>
// CHECK:   asl.slice_width
func IntSlice(x : integer) => bits(8)
begin
  return x[7:0];
end;

// Multi-slice read: x[7:4,3:0] extracts two slices and concatenates.
// CHECK-LABEL: func.func private @MultiSliceRead
// CHECK:   asl.slice
// CHECK:   asl.slice
// CHECK:   asl.concat
func MultiSliceRead(x : bits(32)) => bits(8)
begin
  return x[7:4,3:0];
end;

// Multi-slice write: x[10,3:0] = val sets bit 10 and bits 3:0.
// CHECK-LABEL: func.func private @MultiSliceWrite
// CHECK:   asl.slice_width {{.*}} -> !asl.bits<1>
// CHECK:   asl.set_slice_width
// CHECK:   asl.slice_width {{.*}} -> !asl.bits<4>
// CHECK:   asl.set_slice_width
func MultiSliceWrite(x : bits(16), v : bits(5)) => bits(16)
begin
  var r = x;
  r[10,3:0] = v;
  return r;
end;
