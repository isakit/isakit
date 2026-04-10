// RUN: %sl-opt %s --verify-diagnostics | %sl-opt | FileCheck %s

// CHECK-LABEL: func.func @try_body_only
func.func @try_body_only() {
  // CHECK: ecf.try {
  // CHECK-NEXT: ecf.yield
  // CHECK-NEXT: }
  ecf.try {
    ecf.yield
  }
  return
}

// CHECK-LABEL: func.func @try_single_catch
func.func @try_single_catch(%arg0: i32) {
  // CHECK: ecf.try {
  // CHECK:   ecf.yield
  // CHECK: } catch @MyException(%arg1: i32) {
  // CHECK:   ecf.yield
  // CHECK: }
  ecf.try {
    ecf.yield
  } catch @MyException(%e: i32) {
    ecf.yield
  }
  return
}

// CHECK-LABEL: func.func @try_multiple_catch
func.func @try_multiple_catch() {
  // CHECK: ecf.try {
  // CHECK:   ecf.yield
  // CHECK: } catch @ExcA(%arg0: i32) {
  // CHECK:   ecf.yield
  // CHECK: } catch @ExcB(%arg0: i64) {
  // CHECK:   ecf.yield
  // CHECK: }
  ecf.try {
    ecf.yield
  } catch @ExcA(%a: i32) {
    ecf.yield
  } catch @ExcB(%b: i64) {
    ecf.yield
  }
  return
}

// CHECK-LABEL: func.func @try_otherwise
func.func @try_otherwise() {
  // CHECK: ecf.try {
  // CHECK:   ecf.yield
  // CHECK: } otherwise {
  // CHECK:   ecf.yield
  // CHECK: }
  ecf.try {
    ecf.yield
  } otherwise {
    ecf.yield
  }
  return
}

// CHECK-LABEL: func.func @try_catch_and_otherwise
func.func @try_catch_and_otherwise() {
  // CHECK: ecf.try {
  // CHECK:   ecf.yield
  // CHECK: } catch @Exc(%arg0: i32) {
  // CHECK:   ecf.yield
  // CHECK: } otherwise {
  // CHECK:   ecf.yield
  // CHECK: }
  ecf.try {
    ecf.yield
  } catch @Exc(%e: i32) {
    ecf.yield
  } otherwise {
    ecf.yield
  }
  return
}

// CHECK-LABEL: func.func @try_with_results
func.func @try_with_results(%cond: i1) -> i32 {
  // CHECK: %[[R:.+]] = ecf.try -> (i32) {
  // CHECK:   %[[C:.+]] = arith.constant 1 : i32
  // CHECK:   ecf.yield %[[C]] : i32
  // CHECK: } catch @Exc(%arg1: i32) {
  // CHECK:   ecf.yield %arg1 : i32
  // CHECK: }
  %r = ecf.try -> (i32) {
    %c = arith.constant 1 : i32
    ecf.yield %c : i32
  } catch @Exc(%e: i32) {
    ecf.yield %e : i32
  }
  return %r : i32
}

// CHECK-LABEL: func.func @try_with_multiple_results
func.func @try_with_multiple_results() -> (i32, i64) {
  // CHECK: %[[R:.+]]:2 = ecf.try -> (i32, i64) {
  %r:2 = ecf.try -> (i32, i64) {
    %a = arith.constant 1 : i32
    %b = arith.constant 2 : i64
    ecf.yield %a, %b : i32, i64
  } catch @Exc(%e: i32) {
    %c = arith.constant 0 : i32
    %d = arith.constant 0 : i64
    ecf.yield %c, %d : i32, i64
  }
  return %r#0, %r#1 : i32, i64
}

// CHECK-LABEL: func.func @throw_basic
func.func @throw_basic(%payload: i32) {
  // CHECK: ecf.throw @MyException(%arg0 : i32)
  ecf.throw @MyException(%payload : i32)
}

// CHECK-LABEL: func.func @throw_in_try
func.func @throw_in_try(%val: i32) {
  // CHECK: ecf.try {
  // CHECK:   ecf.throw @Exc(%arg0 : i32)
  // CHECK: } catch @Exc(%arg1: i32) {
  // CHECK:   ecf.yield
  // CHECK: }
  ecf.try {
    ecf.throw @Exc(%val : i32)
  } catch @Exc(%e: i32) {
    ecf.yield
  }
  return
}

// CHECK-LABEL: func.func @try_nested
func.func @try_nested(%val: i32) {
  // CHECK: ecf.try {
  // CHECK:   ecf.try {
  // CHECK:     ecf.throw @Inner(%arg0 : i32)
  // CHECK:   } catch @Inner(%arg1: i32) {
  // CHECK:     ecf.yield
  // CHECK:   }
  // CHECK:   ecf.yield
  // CHECK: } catch @Outer(%arg1: i32) {
  // CHECK:   ecf.yield
  // CHECK: }
  ecf.try {
    ecf.try {
      ecf.throw @Inner(%val : i32)
    } catch @Inner(%e: i32) {
      ecf.yield
    }
    ecf.yield
  } catch @Outer(%e2: i32) {
    ecf.yield
  }
  return
}

// CHECK-LABEL: func.func @try_with_control_flow
func.func @try_with_control_flow(%cond: i1, %val: i32) {
  // CHECK: ecf.try {
  ecf.try {
    cf.cond_br %cond, ^then, ^else
  ^then:
    ecf.throw @Exc(%val : i32)
  ^else:
    ecf.yield
  } catch @Exc(%e: i32) {
    ecf.yield
  }
  return
}
