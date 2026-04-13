// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

func MixedAdd(x: bits(8), y: integer) => bits(8)
begin
  return x + y;
end;

func MixedMul(x: integer, y: real) => real
begin
  return x * y;
end;

func RealDiv(x: real, y: real) => real
begin
  return x / y;
end;

func RealCmp(x: real, y: real) => boolean
begin
  return x < y;
end;

func ATCBits{N}(x: bits(4)) => bits(N)
begin
  return x as bits(N);
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @ATCBits
// CHECK: ap.bits.from_static

// CHECK-LABEL: func.func private @RealCmp
// CHECK: ap.cmpr lt

// CHECK-LABEL: func.func private @RealDiv
// CHECK: ap.divr

// CHECK-LABEL: func.func private @MixedMul
// CHECK: ap.int_to_real
// CHECK: ap.mulr

// CHECK-LABEL: func.func private @MixedAdd
// CHECK: ap.trunci %{{.*}} : !ap.int -> i8
// CHECK: comb.add
