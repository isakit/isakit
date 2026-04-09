// RUN: %asl-translate --export-c %s | FileCheck %s

// CHECK-LABEL: void test_globals(void) {
// CHECK:   uint64_t v0 = _PC;
// CHECK:   _PC = v0;
func.func @test_globals() {
  %0 = asl.read_global "_PC" : i32
  asl.write_global "_PC", %0 : i32
  // Second read to ensure first read has multiple uses and isn't inlined.
  %1 = asl.read_global "_PC" : i32
  return
}
