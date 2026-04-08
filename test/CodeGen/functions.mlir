// RUN: %asl-translate --export-c %s | FileCheck %s

// Calls are never inlined (side effects).
// CHECK-LABEL: uint64_t test_call_with_result(uint64_t arg0) {
// CHECK:   uint64_t v0 = callee(arg0);
// CHECK:   return v0;
func.func @callee(%x : !asl.bits<32>) -> !asl.bits<32> {
  return %x : !asl.bits<32>
}
func.func @test_call_with_result(%a : !asl.bits<32>) -> !asl.bits<32> {
  %0 = func.call @callee(%a) : (!asl.bits<32>) -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: void test_call_void(uint64_t arg0) {
// CHECK:   void_callee(arg0);
func.func @void_callee(%x : !asl.bits<32>) {
  return
}
func.func @test_call_void(%a : !asl.bits<32>) {
  func.call @void_callee(%a) : (!asl.bits<32>) -> ()
  return
}
