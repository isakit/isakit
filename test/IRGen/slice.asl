// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// CHECK: asl.func @Range
// CHECK:   asl.slice_width {{.*}} : !asl.bits<32> -> !asl.bits<7>
func Range(x : bits(32)) => bits(7)
begin
  return x[6:0];
end;

// CHECK: asl.func @SingleBit
// CHECK:   asl.slice_width {{.*}} : !asl.bits<32> -> !asl.bits<1>
func SingleBit(x : bits(32)) => bits(1)
begin
  return x[31];
end;

// CHECK: asl.func @WidthSlice
// CHECK:   asl.slice_width {{.*}} : !asl.bits<32> -> !asl.bits<8>
func WidthSlice(x : bits(32)) => bits(8)
begin
  return x[0 +: 8];
end;
