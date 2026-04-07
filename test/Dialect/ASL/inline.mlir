// RUN: %asl-opt --inline %s | FileCheck %s

// CHECK-LABEL: func.func @call_simple
// CHECK-NOT: func.call
// CHECK:   asl.add_bits %arg0, %arg1
// CHECK:   return
func.func @call_simple(%a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  %0 = call @add(%a, %b) : (!asl.bits<32>, !asl.bits<32>) -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

func.func @add(%a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  %0 = asl.add_bits %a, %b : !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: func.func @call_void
// CHECK-NOT: func.call
// CHECK:   return
func.func @call_void() {
  call @nop() : () -> ()
  return
}

func.func @nop() {
  return
}

// Transitive inlining: caller -> f -> g all collapse.
// CHECK-LABEL: func.func @call_transitive
// CHECK-NOT: func.call
// CHECK:   asl.add_int %arg0, %arg1
// CHECK:   return
func.func @call_transitive(%a : !asl.int, %b : !asl.int) -> !asl.int {
  %0 = call @wrap_add(%a, %b) : (!asl.int, !asl.int) -> !asl.int
  return %0 : !asl.int
}

func.func @wrap_add(%a : !asl.int, %b : !asl.int) -> !asl.int {
  %0 = call @add_int(%a, %b) : (!asl.int, !asl.int) -> !asl.int
  return %0 : !asl.int
}

func.func @add_int(%a : !asl.int, %b : !asl.int) -> !asl.int {
  %0 = asl.add_int %a, %b : !asl.int
  return %0 : !asl.int
}

// Multiple results.
// CHECK-LABEL: func.func @call_multi_result
// CHECK-NOT: func.call
// CHECK-DAG: asl.add_int
// CHECK-DAG: asl.mul_int
// CHECK:   return
func.func @call_multi_result(%a : !asl.int, %b : !asl.int) -> (!asl.int, !asl.int) {
  %0, %1 = call @add_and_mul(%a, %b) : (!asl.int, !asl.int) -> (!asl.int, !asl.int)
  return %0, %1 : !asl.int, !asl.int
}

func.func @add_and_mul(%a : !asl.int, %b : !asl.int) -> (!asl.int, !asl.int) {
  %0 = asl.add_int %a, %b : !asl.int
  %1 = asl.mul_int %a, %b : !asl.int
  return %0, %1 : !asl.int, !asl.int
}
