// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_int
asl.func @test_int(%a : !asl.int, %b : !asl.int) -> !asl.int {
  // CHECK: asl.add_int %arg0, %arg1 : !asl.int
  %r = asl.add_int %a, %b : !asl.int
  asl.return %r : !asl.int
}

// CHECK-LABEL: asl.func @test_bits
asl.func @test_bits(%a : !asl.bits<32>, %b : !asl.bits<64>) -> !asl.bits<32> {
  // CHECK: !asl.bits<32>
  // CHECK: !asl.bits<64>
  asl.return %a : !asl.bits<32>
}

// CHECK-LABEL: asl.func @test_bits_zero_width
asl.func @test_bits_zero_width(%a : !asl.bits<0>) {
  // CHECK: !asl.bits<0>
  asl.return
}

// CHECK-LABEL: asl.func @test_real
asl.func @test_real(%a : !asl.real) -> !asl.real {
  // CHECK: !asl.real
  asl.return %a : !asl.real
}

// CHECK-LABEL: asl.func @test_string
asl.func @test_string(%a : !asl.string) -> !asl.string {
  // CHECK: !asl.string
  asl.return %a : !asl.string
}

// CHECK-LABEL: asl.func @test_enum
asl.func @test_enum(%a : !asl.enum<"AccType">) -> !asl.enum<"AccType"> {
  // CHECK: !asl.enum<"AccType">
  asl.return %a : !asl.enum<"AccType">
}

// CHECK-LABEL: asl.func @test_record
asl.func @test_record(%r : !asl.record<"ProcState", {N : !asl.bits<1>, Z : !asl.bits<1>}>) -> !asl.record<"ProcState", {N : !asl.bits<1>, Z : !asl.bits<1>}> {
  // CHECK: !asl.record<"ProcState", {N : !asl.bits<1>, Z : !asl.bits<1>}>
  asl.return %r : !asl.record<"ProcState", {N : !asl.bits<1>, Z : !asl.bits<1>}>
}

// CHECK-LABEL: asl.func @test_exception
asl.func @test_exception(%e : !asl.exception<"ExcType", {msg : !asl.string}>) -> !asl.exception<"ExcType", {msg : !asl.string}> {
  // CHECK: !asl.exception<"ExcType", {msg : !asl.string}>
  asl.return %e : !asl.exception<"ExcType", {msg : !asl.string}>
}

// CHECK-LABEL: asl.func @test_array
asl.func @test_array(%a : !asl.array<4, !asl.bits<64>>) -> !asl.array<4, !asl.bits<64>> {
  // CHECK: !asl.array<4, !asl.bits<64>>
  asl.return %a : !asl.array<4, !asl.bits<64>>
}

// CHECK-LABEL: asl.func @test_enum_array
asl.func @test_enum_array(%a : !asl.enum_array<"Color", !asl.bits<8>>) -> !asl.enum_array<"Color", !asl.bits<8>> {
  // CHECK: !asl.enum_array<"Color", !asl.bits<8>>
  asl.return %a : !asl.enum_array<"Color", !asl.bits<8>>
}

// CHECK-LABEL: asl.func @test_boolean
asl.func @test_boolean(%a : i1) -> i1 {
  // CHECK: i1
  asl.return %a : i1
}
