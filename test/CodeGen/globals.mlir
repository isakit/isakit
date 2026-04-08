// RUN: %asl-translate --export-c %s | FileCheck %s

// CHECK-LABEL: void test_globals(void) {
// CHECK:   uint64_t v0 = _PC;
// CHECK:   _PC = v0;
func.func @test_globals() {
  %0 = asl.read_global "_PC" : !asl.bits<32>
  asl.write_global "_PC", %0 : !asl.bits<32>
  // Second read to ensure first read has multiple uses and isn't inlined.
  %1 = asl.read_global "_PC" : !asl.bits<32>
  return
}
