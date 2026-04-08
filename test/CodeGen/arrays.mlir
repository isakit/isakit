// RUN: %asl-translate --export-c %s | FileCheck %s

// CHECK-LABEL: uint64_t test_array_get(asl_array_31_uint64_t arg0, int64_t arg1) {
// CHECK:   return (arg0.data[arg1]);
func.func @test_array_get(%arr : !asl.array<31, !asl.bits<32>>, %i : !asl.int) -> !asl.bits<32> {
  %0 = asl.array_get %arr, %i : !asl.array<31, !asl.bits<32>>, !asl.int -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

// Single-use array_set mutates in place.
// CHECK-LABEL: asl_array_31_uint64_t test_array_set(asl_array_31_uint64_t arg0, int64_t arg1, uint64_t arg2) {
// CHECK:   arg0.data[arg1] = arg2;
// CHECK:   return arg0;
func.func @test_array_set(%arr : !asl.array<31, !asl.bits<32>>, %i : !asl.int, %v : !asl.bits<32>) -> !asl.array<31, !asl.bits<32>> {
  %0 = asl.array_set %arr, %i, %v : !asl.array<31, !asl.bits<32>>, !asl.int, !asl.bits<32> -> !asl.array<31, !asl.bits<32>>
  return %0 : !asl.array<31, !asl.bits<32>>
}
