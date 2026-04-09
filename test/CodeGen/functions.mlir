// RUN: %asl-translate --export-c %s | FileCheck %s

// Calls are never inlined (side effects).
// CHECK-LABEL: uint64_t test_call_with_result(uint64_t arg0) {
// CHECK:   uint64_t v0 = callee(arg0);
// CHECK:   return v0;
func.func @callee(%x : i32) -> i32 {
  return %x : i32
}
func.func @test_call_with_result(%a : i32) -> i32 {
  %0 = func.call @callee(%a) : (i32) -> i32
  return %0 : i32
}

// CHECK-LABEL: void test_call_void(uint64_t arg0) {
// CHECK:   void_callee(arg0);
func.func @void_callee(%x : i32) {
  return
}
func.func @test_call_void(%a : i32) {
  func.call @void_callee(%a) : (i32) -> ()
  return
}
