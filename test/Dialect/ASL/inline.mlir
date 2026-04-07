// RUN: %asl-opt --inline %s | FileCheck %s

// CHECK-LABEL: asl.func @call_simple
// CHECK-NOT: asl.call
// CHECK:   asl.add_bits %arg0, %arg1
// CHECK:   asl.return
asl.func @call_simple(%a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  %0 = asl.call @add(%a, %b) : (!asl.bits<32>, !asl.bits<32>) -> !asl.bits<32>
  asl.return %0 : !asl.bits<32>
}

asl.func @add(%a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  %0 = asl.add_bits %a, %b : !asl.bits<32>
  asl.return %0 : !asl.bits<32>
}

// CHECK-LABEL: asl.func @call_void
// CHECK-NOT: asl.call
// CHECK:   asl.return
asl.func @call_void() {
  asl.call @nop() : () -> ()
  asl.return
}

asl.func @nop() {
  asl.return
}

// Transitive inlining: caller -> f -> g all collapse.
// CHECK-LABEL: asl.func @call_transitive
// CHECK-NOT: asl.call
// CHECK:   asl.add_int %arg0, %arg1
// CHECK:   asl.return
asl.func @call_transitive(%a : !asl.int, %b : !asl.int) -> !asl.int {
  %0 = asl.call @wrap_add(%a, %b) : (!asl.int, !asl.int) -> !asl.int
  asl.return %0 : !asl.int
}

asl.func @wrap_add(%a : !asl.int, %b : !asl.int) -> !asl.int {
  %0 = asl.call @add_int(%a, %b) : (!asl.int, !asl.int) -> !asl.int
  asl.return %0 : !asl.int
}

asl.func @add_int(%a : !asl.int, %b : !asl.int) -> !asl.int {
  %0 = asl.add_int %a, %b : !asl.int
  asl.return %0 : !asl.int
}

// Multiple results.
// CHECK-LABEL: asl.func @call_multi_result
// CHECK-NOT: asl.call
// CHECK-DAG: asl.add_int
// CHECK-DAG: asl.mul_int
// CHECK:   asl.return
asl.func @call_multi_result(%a : !asl.int, %b : !asl.int) -> (!asl.int, !asl.int) {
  %0, %1 = asl.call @add_and_mul(%a, %b) : (!asl.int, !asl.int) -> (!asl.int, !asl.int)
  asl.return %0, %1 : !asl.int, !asl.int
}

asl.func @add_and_mul(%a : !asl.int, %b : !asl.int) -> (!asl.int, !asl.int) {
  %0 = asl.add_int %a, %b : !asl.int
  %1 = asl.mul_int %a, %b : !asl.int
  asl.return %0, %1 : !asl.int, !asl.int
}
