// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_if
asl.func @test_if(%cond : i1, %a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  // CHECK: asl.if %arg0 -> (!asl.bits<32>) {
  %r = asl.if %cond -> (!asl.bits<32>) {
    // CHECK-NEXT: asl.yield %arg1
    asl.yield %a : !asl.bits<32>
  // CHECK: } else {
  } else {
    // CHECK-NEXT: asl.yield %arg2
    asl.yield %b : !asl.bits<32>
  }
  asl.return %r : !asl.bits<32>
}

// CHECK-LABEL: asl.func @test_if_no_result
asl.func @test_if_no_result(%cond : i1) {
  // CHECK: asl.if %arg0 {
  asl.if %cond {
    asl.yield
  }
  asl.return
}

// CHECK-LABEL: asl.func @test_for
asl.func @test_for(%lo : !asl.int, %hi : !asl.int, %init : !asl.bits<32>) -> !asl.bits<32> {
  // CHECK: asl.for %arg3 = %arg0 to %arg1 iter_args(%arg4 = %arg2) -> (!asl.bits<32>)
  %r = asl.for %i = %lo to %hi iter_args(%acc = %init) -> (!asl.bits<32>) {
    asl.yield %acc : !asl.bits<32>
  }
  asl.return %r : !asl.bits<32>
}

// CHECK-LABEL: asl.func @test_for_downto
asl.func @test_for_downto(%lo : !asl.int, %hi : !asl.int) {
  // CHECK: asl.for %arg2 = %arg1 downto %arg0
  asl.for %i = %hi downto %lo {
    asl.yield
  }
  asl.return
}

// CHECK-LABEL: asl.func @test_early_return
asl.func @test_early_return(%cond : i1, %a : !asl.bits<32>, %b : !asl.bits<32>) -> !asl.bits<32> {
  // CHECK: asl.if %arg0 {
  asl.if %cond {
    // CHECK: asl.return %arg1
    asl.return %a : !asl.bits<32>
  }
  asl.return %b : !asl.bits<32>
}
