// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

func IntAdd(a: integer, b: integer) => integer
begin return a + b; end;

func IntSub(a: integer, b: integer) => integer
begin return a - b; end;

func IntMul(a: integer, b: integer) => integer
begin return a * b; end;

func IntDiv(a: integer, b: integer) => integer
begin return a DIV b; end;

func IntDivrm(a: integer, b: integer) => integer
begin return a DIVRM b; end;

func IntMod(a: integer, b: integer) => integer
begin return a MOD b; end;

func IntPow(a: integer, b: integer) => integer
begin return a ^ b; end;

func IntShl(a: integer, b: integer) => integer
begin return a << b; end;

func IntShr(a: integer, b: integer) => integer
begin return a >> b; end;

func IntNeg(a: integer) => integer
begin return -a; end;

func BvAdd(a: bits(8), b: bits(8)) => bits(8)
begin return a + b; end;

func BvSub(a: bits(8), b: bits(8)) => bits(8)
begin return a - b; end;

func BvAnd(a: bits(8), b: bits(8)) => bits(8)
begin return a AND b; end;

func BvOr(a: bits(8), b: bits(8)) => bits(8)
begin return a OR b; end;

func BvXor(a: bits(8), b: bits(8)) => bits(8)
begin return a XOR b; end;

func BvNot(a: bits(8)) => bits(8)
begin return NOT a; end;

func BvConcat(a: bits(4), b: bits(4)) => bits(8)
begin return a :: b; end;

func IntEq(a: integer, b: integer) => boolean
begin return a == b; end;

func IntLt(a: integer, b: integer) => boolean
begin return a < b; end;

func IntGe(a: integer, b: integer) => boolean
begin return a >= b; end;

func BvEq(a: bits(8), b: bits(8)) => boolean
begin return a == b; end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @BvEq
// CHECK: comb.icmp eq

// CHECK-LABEL: func.func private @IntGe
// CHECK: ap.cmpi ge

// CHECK-LABEL: func.func private @IntLt
// CHECK: ap.cmpi lt

// CHECK-LABEL: func.func private @IntEq
// CHECK: ap.cmpi eq

// CHECK-LABEL: func.func private @BvConcat
// CHECK: comb.concat

// CHECK-LABEL: func.func private @BvNot
// CHECK: hw.constant -1 : i8
// CHECK: comb.xor

// CHECK-LABEL: func.func private @BvXor
// CHECK: comb.xor

// CHECK-LABEL: func.func private @BvOr
// CHECK: comb.or

// CHECK-LABEL: func.func private @BvAnd
// CHECK: comb.and

// CHECK-LABEL: func.func private @BvSub
// CHECK: comb.sub

// CHECK-LABEL: func.func private @BvAdd
// CHECK: comb.add

// CHECK-LABEL: func.func private @IntNeg
// CHECK: ap.negi

// CHECK-LABEL: func.func private @IntShr
// CHECK: ap.shri

// CHECK-LABEL: func.func private @IntShl
// CHECK: ap.shli

// CHECK-LABEL: func.func private @IntPow
// CHECK: ap.powi

// CHECK-LABEL: func.func private @IntMod
// CHECK: ap.modi

// CHECK-LABEL: func.func private @IntDivrm
// CHECK: ap.floordivi

// CHECK-LABEL: func.func private @IntDiv
// CHECK: ap.divi

// CHECK-LABEL: func.func private @IntMul
// CHECK: ap.muli

// CHECK-LABEL: func.func private @IntSub
// CHECK: ap.subi

// CHECK-LABEL: func.func private @IntAdd
// CHECK: ap.addi
