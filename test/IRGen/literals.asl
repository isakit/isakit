// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

func IntLiteral() => integer
begin
  return 42;
end;

func NegIntLiteral() => integer
begin
  return -7;
end;

func BoolTrue() => boolean
begin
  return TRUE;
end;

func BoolFalse() => boolean
begin
  return FALSE;
end;

func BvLiteral() => bits(4)
begin
  return '1010';
end;

func BvLiteral8() => bits(8)
begin
  return '11111111';
end;

type Color of enumeration { Color_RED, Color_GREEN, Color_BLUE };

func EnumLiteral() => Color
begin
  return Color_GREEN;
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @EnumLiteral
// CHECK: arith.constant 1 : i2

// CHECK-LABEL: func.func private @BvLiteral8
// CHECK: arith.constant {{.*}} : i8

// CHECK-LABEL: func.func private @BvLiteral
// CHECK: arith.constant {{.*}} : i4

// CHECK-LABEL: func.func private @BoolFalse
// CHECK: arith.constant false

// CHECK-LABEL: func.func private @BoolTrue
// CHECK: arith.constant true

// CHECK-LABEL: func.func private @NegIntLiteral
// CHECK: ap.negi

// CHECK-LABEL: func.func private @IntLiteral
// CHECK: ap.constant 42
