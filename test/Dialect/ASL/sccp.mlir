// RUN: %asl-opt --sccp %s | FileCheck %s

// SCCP propagates constants through a chain of operations.
// CHECK-LABEL: asl.func @const_chain
// CHECK:   %[[R:.*]] = asl.const.int 50
// CHECK:   asl.return %[[R]]
asl.func @const_chain() -> !asl.int {
  %c2 = asl.const.int 2
  %c3 = asl.const.int 3
  %0 = asl.add_int %c2, %c3 : !asl.int
  %c10 = asl.const.int 10
  %1 = asl.mul_int %0, %c10 : !asl.int
  asl.return %1 : !asl.int
}

// SCCP resolves a known-true condition and propagates the then-branch value.
// CHECK-LABEL: asl.func @const_if_true
// CHECK:   %[[R:.*]] = asl.const.int 11
// CHECK:   asl.return %[[R]]
asl.func @const_if_true() -> !asl.int {
  %true = arith.constant true
  %c1 = asl.const.int 1
  %c2 = asl.const.int 2
  %0 = asl.if %true -> (!asl.int) {
    asl.yield %c1 : !asl.int
  } else {
    asl.yield %c2 : !asl.int
  }
  %c10 = asl.const.int 10
  %1 = asl.add_int %0, %c10 : !asl.int
  asl.return %1 : !asl.int
}

// SCCP resolves a known-false condition and propagates the else-branch value.
// CHECK-LABEL: asl.func @const_if_false
// CHECK:   %[[R:.*]] = asl.const.bits 255 : !asl.bits<8>
// CHECK:   asl.return %[[R]]
asl.func @const_if_false() -> !asl.bits<8> {
  %false = arith.constant false
  %c0 = asl.const.bits 0 : !asl.bits<8>
  %cff = asl.const.bits 255 : !asl.bits<8>
  %0 = asl.if %false -> (!asl.bits<8>) {
    asl.yield %c0 : !asl.bits<8>
  } else {
    asl.yield %cff : !asl.bits<8>
  }
  asl.return %0 : !asl.bits<8>
}

// When the condition is unknown, SCCP cannot resolve the if.
// CHECK-LABEL: asl.func @unknown_cond
// CHECK:   asl.if
// CHECK:   asl.return
asl.func @unknown_cond(%cond : i1) -> !asl.int {
  %c1 = asl.const.int 1
  %c2 = asl.const.int 2
  %0 = asl.if %cond -> (!asl.int) {
    asl.yield %c1 : !asl.int
  } else {
    asl.yield %c2 : !asl.int
  }
  asl.return %0 : !asl.int
}
