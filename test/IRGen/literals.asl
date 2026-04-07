// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

type Color of enumeration {Red, Green, Blue};

// CHECK: func.func private @IntLit
// CHECK:   asl.const.int 42
func IntLit() => integer
begin
  return 42;
end;

// CHECK: func.func private @BoolLit
// CHECK:   arith.constant true
func BoolLit() => boolean
begin
  return TRUE;
end;

// CHECK: func.func private @BitsLit
// CHECK:   asl.const.bits 10 : !asl.bits<4>
func BitsLit() => bits(4)
begin
  return '1010';
end;

// CHECK: func.func private @StringLit
// CHECK:   asl.const.string "hello"
func StringLit() => string
begin
  return "hello";
end;

// CHECK: func.func private @BigInt
// CHECK:   asl.const.int 123456789012345678901234567890
func BigInt() => integer
begin
  return 123456789012345678901234567890;
end;

// CHECK: func.func private @BigBits
// CHECK:   asl.const.bits 340282366920938463463374607431768211455 : !asl.bits<128>
func BigBits() => bits(128)
begin
  return '11111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111111';
end;

// CHECK: func.func private @EnumLit
// CHECK:   asl.enum_constant "Red" : !asl.enum<"Color">
func EnumLit() => Color
begin
  return Red;
end;
