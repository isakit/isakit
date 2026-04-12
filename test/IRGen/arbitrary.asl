// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

func ArbitraryInt() => integer
begin
  return ARBITRARY : integer;
end;

func ArbitraryReal() => real
begin
  return ARBITRARY : real;
end;

func ArbitraryBool() => boolean
begin
  return ARBITRARY : boolean;
end;

func ArbitraryBv() => bits(8)
begin
  return ARBITRARY : bits(8);
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @ArbitraryBv
// CHECK: arith.constant 0 : i8

// CHECK-LABEL: func.func private @ArbitraryBool
// CHECK: arith.constant false

// CHECK-LABEL: func.func private @ArbitraryReal
// CHECK: ap.rarbitrary

// CHECK-LABEL: func.func private @ArbitraryInt
// CHECK: ap.arbitrary
