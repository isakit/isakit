// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// CHECK-LABEL: asl.func @NegInt
// CHECK:   asl.neg_int
func NegInt(x : integer) => integer
begin
  return -x;
end;

// CHECK-LABEL: asl.func @NotBits
// CHECK:   asl.not_bits
func NotBits(x : bits(32)) => bits(32)
begin
  return NOT x;
end;

// CHECK-LABEL: asl.func @BoolNot
// CHECK:   arith.xori
func BoolNot(x : boolean) => boolean
begin
  return !x;
end;
