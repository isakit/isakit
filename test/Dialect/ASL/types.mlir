// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: func.func @test_int
func.func @test_int(%a : !asl.int, %b : !asl.int) -> !asl.int {
  // CHECK: asl.add_int %arg0, %arg1 : !asl.int
  %r = asl.add_int %a, %b : !asl.int
  return %r : !asl.int
}

// CHECK-LABEL: func.func @test_bits
func.func @test_bits(%a : i32, %b : i64) -> i32 {
  // CHECK: i32
  // CHECK: i64
  return %a : i32
}

// CHECK-LABEL: func.func @test_bits_zero_width
func.func @test_bits_zero_width(%a : i0) {
  // CHECK: i0
  return
}

// CHECK-LABEL: func.func @test_real
func.func @test_real(%a : !asl.real) -> !asl.real {
  // CHECK: !asl.real
  return %a : !asl.real
}

// CHECK-LABEL: func.func @test_string
func.func @test_string(%a : !asl.string) -> !asl.string {
  // CHECK: !asl.string
  return %a : !asl.string
}

// CHECK-LABEL: func.func @test_enum
func.func @test_enum(%a : !asl.enum<"AccType">) -> !asl.enum<"AccType"> {
  // CHECK: !asl.enum<"AccType">
  return %a : !asl.enum<"AccType">
}

// CHECK-LABEL: func.func @test_record
func.func @test_record(%r : !asl.record<"ProcState", {N : i1, Z : i1}>) -> !asl.record<"ProcState", {N : i1, Z : i1}> {
  // CHECK: !asl.record<"ProcState", {N : i1, Z : i1}>
  return %r : !asl.record<"ProcState", {N : i1, Z : i1}>
}

// CHECK-LABEL: func.func @test_exception
func.func @test_exception(%e : !asl.exception<"ExcType", {msg : !asl.string}>) -> !asl.exception<"ExcType", {msg : !asl.string}> {
  // CHECK: !asl.exception<"ExcType", {msg : !asl.string}>
  return %e : !asl.exception<"ExcType", {msg : !asl.string}>
}

// CHECK-LABEL: func.func @test_array
func.func @test_array(%a : !asl.array<4, i64>) -> !asl.array<4, i64> {
  // CHECK: !asl.array<4, i64>
  return %a : !asl.array<4, i64>
}

// CHECK-LABEL: func.func @test_enum_array
func.func @test_enum_array(%a : !asl.enum_array<"Color", i8>) -> !asl.enum_array<"Color", i8> {
  // CHECK: !asl.enum_array<"Color", i8>
  return %a : !asl.enum_array<"Color", i8>
}

// CHECK-LABEL: func.func @test_boolean
func.func @test_boolean(%a : i1) -> i1 {
  // CHECK: i1
  return %a : i1
}
