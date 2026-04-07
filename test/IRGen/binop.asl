// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// CHECK: func.func private @IntOps
// CHECK:   asl.add_int
// CHECK:   asl.sub_int
// CHECK:   asl.mul_int
func IntOps(x : integer, y : integer) => integer
begin
  let a = x + y;
  let b = x - y;
  return x * y;
end;

// CHECK: func.func private @BitsOps
// CHECK:   asl.add_bits
// CHECK:   asl.and_bits
// CHECK:   asl.or_bits
// CHECK:   asl.xor_bits
func BitsOps(x : bits(32), y : bits(32)) => bits(32)
begin
  let a = x + y;
  let b = x AND y;
  let c = x OR y;
  return x XOR y;
end;

// CHECK: func.func private @IntCompare
// CHECK:   asl.eq_int
// CHECK:   asl.lt_int
func IntCompare(x : integer, y : integer) => boolean
begin
  let a = x == y;
  return x < y;
end;

// CHECK: func.func private @BitsCompare
// CHECK:   asl.eq_bits
// CHECK:   asl.ne_bits
func BitsCompare(x : bits(32), y : bits(32)) => boolean
begin
  let a = x == y;
  return x != y;
end;

// CHECK: func.func private @RealOps
// CHECK:   asl.add_real
// CHECK:   asl.mul_real
func RealOps(x : real, y : real) => real
begin
  let a = x + y;
  return x * y;
end;

// CHECK-LABEL: func.func private @RealPow
// CHECK:   asl.exp_real
func RealPow(x : real, n : integer) => real
begin
  return x ^ n;
end;

// CHECK: func.func private @BvConcat
// CHECK:   asl.concat
func BvConcat(x : bits(16), y : bits(16)) => bits(32)
begin
  return x :: y;
end;

// CHECK-LABEL: func.func private @ShortAnd
// CHECK:   scf.if %arg0 -> (i1)
// CHECK:     scf.yield %arg1
// CHECK:   } else {
// CHECK:     arith.constant false
func ShortAnd(a : boolean, b : boolean) => boolean
begin
  return a && b;
end;

// CHECK-LABEL: func.func private @ShortOr
// CHECK:   scf.if %arg0 -> (i1)
// CHECK:     arith.constant true
// CHECK:   } else {
// CHECK:     scf.yield %arg1
func ShortOr(a : boolean, b : boolean) => boolean
begin
  return a || b;
end;
