// RUN: %asl-translate --export-c %s | FileCheck %s

// CHECK-LABEL: uint64_t test_lsl(uint64_t arg0, int64_t arg1) {
// CHECK:   return (asl_LSL(arg0, 32, arg1));
func.func @test_lsl(%x : !asl.bits<32>, %s : !asl.int) -> !asl.bits<32> {
  %0 = asl.lsl %x, %s : !asl.bits<32>, !asl.int -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: uint64_t test_lsr(uint64_t arg0, int64_t arg1) {
// CHECK:   return (asl_LSR(arg0, 32, arg1));
func.func @test_lsr(%x : !asl.bits<32>, %s : !asl.int) -> !asl.bits<32> {
  %0 = asl.lsr %x, %s : !asl.bits<32>, !asl.int -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: uint64_t test_asr(uint64_t arg0, int64_t arg1) {
// CHECK:   return (asl_ASR(arg0, 32, arg1));
func.func @test_asr(%x : !asl.bits<32>, %s : !asl.int) -> !asl.bits<32> {
  %0 = asl.asr %x, %s : !asl.bits<32>, !asl.int -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: uint64_t test_ror(uint64_t arg0, int64_t arg1) {
// CHECK:   return (asl_ROR(arg0, 32, arg1));
func.func @test_ror(%x : !asl.bits<32>, %s : !asl.int) -> !asl.bits<32> {
  %0 = asl.ror %x, %s : !asl.bits<32>, !asl.int -> !asl.bits<32>
  return %0 : !asl.bits<32>
}

// CHECK-LABEL: uint64_t test_replicate(uint64_t arg0) {
// CHECK:   return (asl_Replicate(arg0, 8, 32));
func.func @test_replicate(%x : !asl.bits<8>) -> !asl.bits<32> {
  %c = asl.const.int 32
  %0 = asl.replicate %x, %c : !asl.bits<8>, !asl.int -> !asl.bits<32>
  return %0 : !asl.bits<32>
}
