// Runs shared pseudocode of the Arm specification in aslref and in
// isakit-run, and checks that both print the same values.
//
// RUN: cd %arm_asl && %aslref --version-eac1 %arm_files %s > %t.expected
// RUN: cd %arm_asl && %aslref --version-eac1 --no-exec --serialize-bin \
// RUN:   %t.msgpack %arm_files %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-run %t.mlir > %t.actual
// RUN: diff %t.expected %t.actual
// RUN: FileCheck %s < %t.actual
// REQUIRES: aslref, arm-asl

// CHECK: 0x0000000000000000 0x6
// CHECK: 0x80000000 0x9
// CHECK: 0x00000000000000ff 0x00000000000000ff
// CHECK: 0x4004000000000000
// CHECK: 0x40490fdb
// CHECK: 0x3ff8000000000000
// CHECK: 0x40000000
// CHECK: 0x63
// CHECK: 0x0000000000000012
func main() => integer
begin
  let (sum, nzcv) = AddWithCarry{64}(Ones{64}, Zeros{63} :: '1', '0');
  println sum, " ", nzcv;
  let (sum32, nzcv32) = AddWithCarry{32}('0111 1111 1111 1111 1111 1111 1111 1111',
                                         Zeros{31} :: '1', '0');
  println sum32, " ", nzcv32;
  let (wmask, tmask) = DecodeBitMasks{64}('1', '000111', '000000', TRUE);
  println wmask, " ", tmask;
  let fpcr : FPCR_Type = Zeros{64};
  // 1.5 + 1.0 in double precision.
  println(FPAdd{64}(0x3FF8000000000000[63:0], 0x3FF0000000000000[63:0], fpcr));
  // 2.0 * 1.5707963 in single precision.
  println(FPMul{32}(0x40000000[31:0], 0x3FC90FDB[31:0], fpcr));
  // The square root of 2.25.
  println(FPSqrt{64}(0x4002000000000000[63:0], fpcr));
  println(FPRoundInt{32}(0x3FE00000[31:0], fpcr, FPRounding_TIEEVEN, FALSE));
  println(AESSubBytes(Zeros{128})[7:0]);
  println(ShiftReg{64}(0, ShiftType_LSL, 0) OR ZeroExtend{64}('1 0010'));
  return 0;
end;
