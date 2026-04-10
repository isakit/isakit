// RUN: %sl-opt --split-input-file --verify-diagnostics %s

// Catch region must have exactly one block argument.

func.func @catch_no_block_arg() {
  // expected-error @+1 {{catch region 0 must have exactly one block argument, got 0}}
  ecf.try {
    ecf.yield
  } catch @Exc() {
    ecf.yield
  }
  return
}

// -----

// Otherwise region must have no block arguments.

func.func @otherwise_with_block_arg(%val: i32) {
  // expected-error @+1 {{otherwise region must have no block arguments, got 1}}
  ecf.try {
    ecf.yield
  } otherwise {
  ^entry(%e: i32):
    ecf.yield
  }
  return
}

// -----

// Yield must be inside a TryOp.

func.func @yield_outside_try() {
  // expected-error @+1 {{'ecf.yield' op expects parent op 'ecf.try'}}
  ecf.yield
}
