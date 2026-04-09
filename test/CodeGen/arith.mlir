// RUN: %asl-translate --export-c %s | FileCheck %s

// CHECK-LABEL: uint64_t test_xori(uint64_t arg0) {
// CHECK:   return (arg0 ^ (UINT64_C(0x1)));
func.func @test_xori(%x : i1) -> i1 {
  %true = arith.constant true
  %0 = arith.xori %x, %true : i1
  return %0 : i1
}

// CHECK-LABEL: uint64_t test_extui(uint64_t arg0) {
// CHECK:   return ((uint64_t)arg0);
func.func @test_extui(%x : i1) -> i32 {
  %0 = arith.extui %x : i1 to i32
  return %0 : i32
}

// CHECK-LABEL: int64_t test_index_castui(uint64_t arg0) {
// CHECK:   return ((int64_t)arg0);
func.func @test_index_castui(%x : i32) -> index {
  %0 = arith.index_castui %x : i32 to index
  return %0 : index
}
