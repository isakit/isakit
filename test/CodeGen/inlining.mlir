// RUN: %asl-translate --export-c %s | FileCheck %s

// Single-use pure ops are inlined.
// CHECK-LABEL: uint64_t test_single_use(uint64_t arg0, uint64_t arg1) {
// CHECK:   return (bv_add(arg0, arg1, 32));
func.func @test_single_use(%a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  %0 = asl.add_bits %a, %b : !asl.bits<32>
  return %0 : !asl.bits<32>
}

// Multi-use values get a named variable.
// CHECK-LABEL: uint64_t test_multi_use(uint64_t arg0, uint64_t arg1) {
// CHECK:   uint64_t v0 = bv_add(arg0, arg1, 32);
// CHECK:   return (bv_add(v0, v0, 32));
func.func @test_multi_use(%a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  %0 = asl.add_bits %a, %b : !asl.bits<32>
  %1 = asl.add_bits %0, %0 : !asl.bits<32>
  return %1 : !asl.bits<32>
}

// Constants are always inlined, even with multiple uses.
// CHECK-LABEL: int64_t test_const_multi_use(int64_t arg0) {
// CHECK:   return ((arg0 + (42LL)) + (42LL));
func.func @test_const_multi_use(%a : !asl.int) -> !asl.int {
  %c = asl.const.int 42
  %0 = asl.add_int %a, %c : !asl.int
  %1 = asl.add_int %0, %c : !asl.int
  return %1 : !asl.int
}

// Calls are never inlined (side effects).
// CHECK-LABEL: uint64_t test_call_not_inlined(uint64_t arg0) {
// CHECK:   uint64_t v0 = helper(arg0);
// CHECK:   return v0;
func.func @helper(%x : !asl.bits<32>) -> !asl.bits<32> {
  return %x : !asl.bits<32>
}
func.func @test_call_not_inlined(%a : !asl.bits<32>) -> !asl.bits<32> {
  %0 = func.call @helper(%a) : (!asl.bits<32>) -> !asl.bits<32>
  return %0 : !asl.bits<32>
}
