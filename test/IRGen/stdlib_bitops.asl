// RUN: %aslc --emit-mlir %s | %sl-opt | FileCheck %s

func TestBitCount(x: bits(8)) => integer
begin
  return BitCount(x);
end;

func TestHighestSetBit(x: bits(8)) => integer
begin
  return HighestSetBit(x);
end;

func TestLowestSetBit(x: bits(8)) => integer
begin
  return LowestSetBit(x);
end;

func TestReplicate(x: bits(4)) => bits(16)
begin
  return Replicate{16, 4}(x);
end;

func TestROR(x: bits(8), n: integer) => bits(8)
begin
  return ROR{8}(x, n);
end;

func TestROL(x: bits(8), n: integer) => bits(8)
begin
  return ROL{8}(x, n);
end;

func TestLSL(x: bits(8), n: integer) => bits(8)
begin
  return LSL{8}(x, n);
end;

func TestLSR(x: bits(8), n: integer) => bits(8)
begin
  return LSR{8}(x, n);
end;

func TestASR(x: bits(8), n: integer) => bits(8)
begin
  return ASR{8}(x, n);
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @TestASR
// CHECK: ap.bits.from_static
// CHECK: call @ASR

// CHECK-LABEL: func.func private @TestLSR
// CHECK: ap.bits.from_static
// CHECK: call @LSR

// CHECK-LABEL: func.func private @TestLSL
// CHECK: ap.bits.from_static
// CHECK: call @LSL

// CHECK-LABEL: func.func private @TestROL
// CHECK: ap.bits.from_static
// CHECK: call @ROL

// CHECK-LABEL: func.func private @TestROR
// CHECK: ap.bits.from_static
// CHECK: call @ROR

// CHECK-LABEL: func.func private @TestReplicate
// CHECK: ap.bits.from_static
// CHECK: call @Replicate

// CHECK-LABEL: func.func private @TestLowestSetBit
// CHECK: ap.bits.from_static
// CHECK: call @LowestSetBit

// CHECK-LABEL: func.func private @TestHighestSetBit
// CHECK: ap.bits.from_static
// CHECK: call @HighestSetBit

// CHECK-LABEL: func.func private @TestBitCount
// CHECK: ap.bits.from_static
// CHECK: call @BitCount
