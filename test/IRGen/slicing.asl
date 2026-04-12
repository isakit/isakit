// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

func SliceRange(x: bits(8)) => bits(4)
begin
  return x[3:0];
end;

func SliceSingle(x: bits(8)) => bits(1)
begin
  return x[7:7];
end;

func SliceLength(x: bits(8)) => bits(4)
begin
  return x[4 +: 4];
end;

func SliceAssign(x: bits(8), v: bits(4)) => bits(8)
begin
  var r: bits(8) = x;
  r[3:0] = v;
  return r;
end;

func MultiSlice(x: bits(8)) => bits(6)
begin
  return x[7:4, 1:0];
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @MultiSlice
// CHECK: comb.extract
// CHECK: comb.extract
// CHECK: comb.concat

// CHECK-LABEL: func.func private @SliceAssign
// CHECK: comb.extract
// CHECK: comb.concat
// CHECK: var.local.write

// CHECK-LABEL: func.func private @SliceLength
// CHECK: comb.extract %{{.*}} from 4 : (i8) -> i4

// CHECK-LABEL: func.func private @SliceSingle
// CHECK: comb.extract %{{.*}} from 7 : (i8) -> i1

// CHECK-LABEL: func.func private @SliceRange
// CHECK: comb.extract %{{.*}} from 0 : (i8) -> i4
