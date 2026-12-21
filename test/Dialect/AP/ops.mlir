// RUN: isakit-opt %s | isakit-opt | FileCheck %s

// CHECK-LABEL: func.func @integers
func.func @integers(%a: !ap.int, %b: !ap.int) -> !ap.bits {
  // CHECK: ap.int.constant -123456789012345678901234567890
  %c = ap.int.constant -123456789012345678901234567890
  // CHECK: ap.int.add %{{.*}}, %{{.*}}
  %0 = ap.int.add %a, %b
  // CHECK: ap.int.sub
  %1 = ap.int.sub %0, %c
  // CHECK: ap.int.mul
  %2 = ap.int.mul %1, %b
  // CHECK: ap.int.neg
  %3 = ap.int.neg %2
  // CHECK: ap.int.div
  %4 = ap.int.div %3, %b
  // CHECK: ap.int.fdiv
  %5 = ap.int.fdiv %4, %b
  // CHECK: ap.int.mod
  %6 = ap.int.mod %5, %b
  // CHECK: ap.int.pow
  %7 = ap.int.pow %6, %b
  // CHECK: ap.int.shl
  %8 = ap.int.shl %7, %b
  // CHECK: ap.int.shr
  %9 = ap.int.shr %8, %b
  // CHECK: ap.int.cmp le, %{{.*}}, %{{.*}}
  %10 = ap.int.cmp le, %9, %a
  // CHECK: ap.int.floor_log2
  %11 = ap.int.floor_log2 %9
  // CHECK: ap.int.assume %{{.*}} in [%{{.*}} to %{{.*}}, %{{.*}} to %{{.*}}]
  %12 = ap.int.assume %11 in [%a to %b, %c to %c]
  // CHECK: ap.int.assume %{{.*}} in [%{{.*}} to %{{.*}}] asserted
  %asserted = ap.int.assume %11 in [%a to %b] asserted
  // CHECK: ap.int.extract %{{.*}}, %{{.*}}, %{{.*}}
  %13 = ap.int.extract %12, %a, %b
  return %13 : !ap.bits
}

// CHECK-LABEL: func.func @bitvectors
func.func @bitvectors(%x: !ap.bits, %y: !ap.bits, %n: !ap.int) -> !ap.int {
  // CHECK: ap.bits.constant 5 : i4
  %c = ap.bits.constant 5 : i4
  // CHECK: ap.bits.constant 1 : i1
  %one = ap.bits.constant 1 : i1
  // CHECK: ap.bits.constant 0 : i0
  %e = ap.bits.constant 0 : i0
  // CHECK: ap.bits.width
  %w = ap.bits.width %x
  // CHECK: ap.bits.add
  %0 = ap.bits.add %x, %y
  // CHECK: ap.bits.sub
  %1 = ap.bits.sub %0, %y
  // CHECK: ap.bits.and
  %2 = ap.bits.and %1, %y
  // CHECK: ap.bits.or
  %3 = ap.bits.or %2, %y
  // CHECK: ap.bits.xor
  %4 = ap.bits.xor %3, %y
  // CHECK: ap.bits.not
  %5 = ap.bits.not %4
  // CHECK: ap.bits.cmp ne
  %6 = ap.bits.cmp ne, %5, %x
  // CHECK: ap.bits.concat %{{.*}}, %{{.*}}, %{{.*}}
  %7 = ap.bits.concat %5, %c, %e
  // CHECK: ap.bits.extract
  %8 = ap.bits.extract %7, %n, %w
  // CHECK: ap.bits.insert
  %9 = ap.bits.insert %7, %n, %8
  // CHECK: ap.bits.assume_width
  %10 = ap.bits.assume_width %9, %w
  // CHECK: ap.bits.assume_width %{{.*}}, %{{.*}} asserted
  %asserted = ap.bits.assume_width %9, %w asserted
  // CHECK: ap.bits.to_uint
  %11 = ap.bits.to_uint %10
  // CHECK: ap.bits.to_sint
  %12 = ap.bits.to_sint %10
  %13 = ap.int.add %11, %12
  return %13 : !ap.int
}

// CHECK-LABEL: func.func @reals
func.func @reals(%a: !ap.real, %b: !ap.real, %n: !ap.int) -> !ap.int {
  // CHECK: ap.real.constant 7/2
  %c = ap.real.constant 7/2
  // CHECK: ap.real.constant -3
  %d = ap.real.constant -6/2
  // CHECK: ap.real.add
  %0 = ap.real.add %a, %c
  // CHECK: ap.real.sub
  %1 = ap.real.sub %0, %d
  // CHECK: ap.real.mul
  %2 = ap.real.mul %1, %b
  // CHECK: ap.real.neg
  %3 = ap.real.neg %2
  // CHECK: ap.real.div
  %4 = ap.real.div %3, %b
  // CHECK: ap.real.pow
  %5 = ap.real.pow %4, %n
  // CHECK: ap.real.cmp gt
  %6 = ap.real.cmp gt, %5, %a
  // CHECK: ap.real.from_int
  %7 = ap.real.from_int %n
  // CHECK: ap.real.floor
  %8 = ap.real.floor %7
  // CHECK: ap.real.ceil
  %9 = ap.real.ceil %5
  // CHECK: ap.real.trunc
  %10 = ap.real.trunc %5
  %11 = ap.int.add %8, %9
  %12 = ap.int.add %11, %10
  return %12 : !ap.int
}

// CHECK-LABEL: func.func @attributes
// CHECK-SAME: attributes {big = #ap.int<18446744073709551616> : !ap.int, half = #ap.real<-1/2> : !ap.real}
func.func @attributes() attributes {big = #ap.int<18446744073709551616>, half = #ap.real<-2/4>} {
  return
}

// CHECK-LABEL: func.func @clmul
func.func @clmul(%a: !ap.bits, %b: !ap.bits) -> !ap.bits {
  // CHECK: ap.bits.clmul %{{.*}}, %{{.*}}
  %p = ap.bits.clmul %a, %b
  return %p : !ap.bits
}
