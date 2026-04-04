// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_while
asl.func @test_while(%init : !asl.bits<32>) -> !asl.bits<32> {
  // CHECK: asl.while
  %r = asl.while iter_args(%init : !asl.bits<32>) -> (!asl.bits<32>) {
    %zeros = asl.zeros : !asl.bits<32>
    %cond = asl.ne_bits %init, %zeros : !asl.bits<32>
    // CHECK: asl.condition
    asl.condition %cond %init : !asl.bits<32>
  } do {
  ^bb0(%acc : !asl.bits<32>):
    asl.yield %acc : !asl.bits<32>
  }
  asl.return %r : !asl.bits<32>
}

// CHECK-LABEL: asl.func @test_repeat
asl.func @test_repeat() {
  // CHECK: asl.repeat
  asl.repeat {
    asl.yield
  }
  asl.return
}

// CHECK-LABEL: asl.func @test_repeat_looplimit
asl.func @test_repeat_looplimit() {
  // CHECK: asl.repeat looplimit 100
  asl.repeat looplimit 100 {
    asl.yield
  }
  asl.return
}
