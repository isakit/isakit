// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack | FileCheck %s
// REQUIRES: aslref

type Color of enumeration { Red, Green, Blue };

// Each operator with a precondition is guarded by an assertion.
// CHECK-LABEL: func.func @IntOps(%arg0: !ap.int {isa.name = "a"}, %arg1: !ap.int {isa.name = "b"}) -> !ap.int
// CHECK: isa.assert %{{.*}}, "division by a non-positive value"
// CHECK: isa.assert %{{.*}}, "inexact division"
// CHECK: ap.int.div %arg0, %arg1
// CHECK: isa.assert %{{.*}}, "division by a non-positive value"
// CHECK: ap.int.fdiv %arg0, %arg1
// CHECK: isa.assert %{{.*}}, "modulo by a non-positive value"
// CHECK: ap.int.mod %arg0, %arg1
// CHECK: isa.assert %{{.*}}, "negative exponent"
// CHECK: ap.int.pow
// CHECK: isa.assert %{{.*}}, "negative shift"
// CHECK: ap.int.shl %arg0, %arg1
// CHECK: isa.assert %{{.*}}, "negative shift"
// CHECK: ap.int.shr %arg0, %arg1
func IntOps(a: integer, b: integer) => integer
begin
  return (a DIV b) + (a DIVRM b) + (a MOD b) + (a ^ 2) + (a << b) + (a >> b);
end;

// Type parameters lead the arguments, and widths are attached as facts.
// CHECK-LABEL: func.func @BitsOps(%arg0: !ap.int {isa.name = "N", isa.parameter}, %arg1: !ap.bits {isa.name = "x"}, %arg2: !ap.bits {isa.name = "y"}, %arg3: !ap.int {isa.name = "i"})
// CHECK: %[[X:.*]] = ap.bits.assume_width %arg1, %arg0
// CHECK: %[[Y:.*]] = ap.bits.assume_width %arg2, %arg0
// CHECK: %[[AND:.*]] = ap.bits.and %[[X]], %[[Y]]
// CHECK: %[[NOT:.*]] = ap.bits.not %[[X]]
// CHECK: %[[OR:.*]] = ap.bits.or %[[AND]], %[[NOT]]
// CHECK: %[[W:.*]] = ap.bits.width %[[OR]]
// CHECK: %[[I:.*]] = ap.int.extract %arg3, %{{.*}}, %[[W]]
// CHECK: ap.bits.add %[[OR]], %[[I]]
func BitsOps{N}(x: bits(N), y: bits(N), i: integer) => bits(N)
begin
  return ((x AND y) OR (NOT x)) + i;
end;

// CHECK-LABEL: func.func @Slices
// CHECK: %[[X:.*]] = ap.bits.assume_width %arg0
// CHECK: %[[I:.*]] = ap.int.assume %arg1 in [%{{.*}} to %{{.*}}]
// CHECK: isa.assert %{{.*}}, "slice out of range"
// CHECK: %[[A:.*]] = ap.bits.extract %[[X]], %[[I]], %{{.*}}
// CHECK: isa.assert %{{.*}}, "slice out of range"
// CHECK: %[[B:.*]] = ap.bits.extract %[[X]]
// CHECK: ap.bits.concat %[[A]], %[[B]]
func Slices(x: bits(8), i: integer{0..7}) => bits(4)
begin
  return x[i] :: x[2:0];
end;

// CHECK-LABEL: func.func @IntSlice
// CHECK: ap.int.extract %arg0, %{{.*}}, %{{.*}}
func IntSlice(n: integer) => bits(4)
begin
  return n[3:0];
end;

// CHECK-LABEL: func.func @Cond
// CHECK: cf.cond_br %arg0, ^[[T:.*]], ^[[F:.*]]
// CHECK: ^[[T]]:
// CHECK-NEXT: cf.br ^[[J:.*]](%arg1 : !ap.int)
// CHECK: ^[[F]]:
// CHECK-NEXT: cf.br ^[[J]](%arg2 : !ap.int)
// CHECK: ^[[J]](%[[R:.*]]: !ap.int):
// CHECK-NEXT: return %[[R]]
func Cond(c: boolean, a: integer, b: integer) => integer
begin
  return if c then a else b;
end;

// Boolean operators evaluate their right operand only when needed.
// CHECK-LABEL: func.func @Logic
// CHECK: cf.cond_br %arg0, ^{{.*}}, ^{{.*}}(%false
func Logic(a: boolean, b: boolean) => boolean
begin
  return (a && b) || (a ==> b);
end;

// A mask compares the bits it cares about.
// CHECK-LABEL: func.func @Patterns
// CHECK: %[[CARE:.*]] = ap.bits.constant 10 : i4
// CHECK: %[[BITS:.*]] = ap.bits.constant 8 : i4
// CHECK: %[[M:.*]] = ap.bits.and %{{.*}}, %[[CARE]]
// CHECK: ap.bits.cmp eq, %[[M]], %[[BITS]]
// CHECK: ap.int.cmp eq, %arg1
// CHECK: ap.int.cmp ge, %arg1
// CHECK: ap.int.cmp le, %arg1
// CHECK: ap.int.cmp ge, %arg1
// CHECK: arith.xori
func Patterns(x: bits(4), n: integer) => boolean
begin
  return x IN {'1x0x'} && n IN {1, 3..5} && !(n IN {>= 10});
end;

// CHECK-LABEL: func.func @Primitives
// CHECK: ap.bits.to_uint
// CHECK: isa.assert %{{.*}}, "SInt of an empty bitvector"
// CHECK: ap.bits.to_sint
// CHECK-NOT: call
func Primitives(x: bits(4)) => integer
begin
  return UInt(x) + SInt(x);
end;

// CHECK-LABEL: func.func @Reals
// CHECK: isa.assert %{{.*}}, "division by zero"
// CHECK: ap.real.div %arg0
// CHECK: ap.real.from_int %arg1
// CHECK: ap.real.mul
// CHECK: ap.real.floor
func Reals(a: real, n: integer) => integer
begin
  return RoundDown((a / 2.0) * n);
end;

// CHECK-LABEL: func.func @Enums(%arg0: !isa.enum<"Color", ["Red", "Green", "Blue"]> {isa.name = "c"})
// CHECK: %[[G:.*]] = isa.enum.constant "Green"
// CHECK: isa.enum.eq %arg0, %[[G]]
func Enums(c: Color) => boolean
begin
  return c == Green;
end;

// CHECK-LABEL: func.func @Strings
// CHECK: %[[S:.*]] = isa.to_string %arg0 : !ap.int
// CHECK: isa.string.concat %{{.*}}, %[[S]]
func Strings(n: integer) => string
begin
  return "n = " ++ n;
end;

// A type assertion checks the constraint and then records it.
// CHECK-LABEL: func.func @Atc
// CHECK: isa.assert %{{.*}}, "type assertion failed"
// CHECK: %[[R:.*]] = ap.int.assume %arg0 in [%{{.*}} to %{{.*}}] asserted
// CHECK: return %[[R]]
func Atc(n: integer) => integer{0..3}
begin
  return n as integer{0..3};
end;
