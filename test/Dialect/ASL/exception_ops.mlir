// RUN: %asl-opt %s | FileCheck %s

// CHECK-LABEL: asl.func @test_throw
asl.func @test_throw(%s : !asl.string) {
  // CHECK: asl.exception
  %exc = asl.exception "MyError" {msg = %s} : !asl.exception<"MyError", {msg : !asl.string}>
  // CHECK: asl.throw
  asl.throw %exc : !asl.exception<"MyError", {msg : !asl.string}>
}

// CHECK-LABEL: asl.func @test_try_catch
asl.func @test_try_catch(%s : !asl.string) {
  // CHECK: asl.try
  asl.try {
    %exc = asl.exception "MyError" {msg = %s} : !asl.exception<"MyError", {msg : !asl.string}>
    asl.throw %exc : !asl.exception<"MyError", {msg : !asl.string}>
  } catch {
  ^bb0(%e : !asl.exception<"MyError", {msg : !asl.string}>):
    asl.yield
  }
  asl.return
}

// CHECK-LABEL: asl.func @test_unreachable
asl.func @test_unreachable() {
  // CHECK: asl.unreachable
  asl.unreachable
}

// CHECK-LABEL: asl.func @test_assert_type
asl.func @test_assert_type(%x : !asl.int) -> !asl.int {
  // CHECK: asl.assert_type %arg0 : !asl.int -> !asl.int
  %r = asl.assert_type %x : !asl.int -> !asl.int
  asl.return %r : !asl.int
}
