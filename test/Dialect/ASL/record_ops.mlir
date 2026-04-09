// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: func.func @test_record_create
func.func @test_record_create(%n : i1, %z : i1) -> !asl.record<"Flags", {N : i1, Z : i1}> {
  // CHECK: asl.record "Flags" {N = %arg0, Z = %arg1} : !asl.record<"Flags", {N : i1, Z : i1}>
  %r = asl.record "Flags" {N = %n, Z = %z} : !asl.record<"Flags", {N : i1, Z : i1}>
  return %r : !asl.record<"Flags", {N : i1, Z : i1}>
}

// CHECK-LABEL: func.func @test_get_set_field
func.func @test_get_set_field(%r : !asl.record<"Flags", {N : i1, Z : i1}>,
                              %val : i1) {
  // CHECK: asl.get_field "N" %arg0 : !asl.record<"Flags", {N : i1, Z : i1}> -> i1
  %n = asl.get_field "N" %r : !asl.record<"Flags", {N : i1, Z : i1}> -> i1
  // CHECK: asl.set_field "Z" %arg0, %arg1
  %r2 = asl.set_field "Z" %r, %val : !asl.record<"Flags", {N : i1, Z : i1}>, i1 -> !asl.record<"Flags", {N : i1, Z : i1}>
  return
}
