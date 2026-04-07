// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// Constant evaluation of type parameter arithmetic (N-1, N-M, N*M, etc.)

// CHECK-DAG: func.func private @SliceParam_8
// CHECK-DAG: asl.slice_width
func SliceParam{N}(x : bits(N)) => bits(N)
begin
  // Slice with computed bounds: [N-1:0]
  return x[N-1:0];
end;

func CallSliceParam(x : bits(8)) => bits(8)
begin
  return SliceParam{8}(x);
end;

// CHECK-DAG: func.func private @WidthParam_16_8
// CHECK-DAG: !asl.bits<8>
func WidthParam{N, M}(x : bits(M)) => bits(N-M)
begin
  // N-M as a computed bitvector width.
  return x[(N-M)-1:0];
end;

// CHECK-DAG: call @WidthParam_16_8
func CallWidthParam(x : bits(8)) => bits(8)
begin
  return WidthParam{16, 8}(x);
end;

// CHECK-DAG: func.func private @MulParam_4_8
func MulParam{N, M}(x : bits(N)) => bits(N*M)
begin
  return ARBITRARY : bits(N*M);
end;

// CHECK-DAG: call @MulParam_4_8
func CallMulParam(x : bits(4)) => bits(32)
begin
  return MulParam{4, 8}(x);
end;
