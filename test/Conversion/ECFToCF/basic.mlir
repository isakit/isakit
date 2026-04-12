// RUN: %sl-opt --ecf-to-cf %s | FileCheck %s

// Global declarations are created.
// CHECK-DAG: var.global private @__ecf_have_exception : i1
// CHECK-DAG: var.global private @__ecf_exception_tag : i32
// CHECK-DAG: var.global private @__ecf_payload_Exc : i32

// Throw inside try with matching catch: exception is caught.
// CHECK-LABEL: func.func @throw_caught
// CHECK-NOT: ecf.try
// CHECK-NOT: ecf.throw
// CHECK-NOT: ecf.yield
// CHECK: var.global.write @__ecf_have_exception
// CHECK: var.global.write @__ecf_exception_tag
// CHECK: var.global.write @__ecf_payload_Exc
// CHECK: cf.br
// CHECK: var.global.read @__ecf_exception_tag
// CHECK: arith.cmpi eq
// CHECK: cf.cond_br
// CHECK: var.global.write @__ecf_have_exception
// CHECK: var.global.read @__ecf_payload_Exc
func.func @throw_caught(%val: i32) {
  ecf.try {
    ecf.throw @Exc(%val : i32)
  } catch @Exc(%e: i32) {
    ecf.yield
  }
  return
}

// Try with body that yields normally (no throw).
// CHECK-LABEL: func.func @normal_yield
// CHECK-NOT: ecf.try
// CHECK-NOT: ecf.yield
// CHECK: return
func.func @normal_yield() {
  ecf.try {
    ecf.yield
  } catch @Exc(%e: i32) {
    ecf.yield
  }
  return
}

// Multiple catch handlers: dispatch checks each tag in order.
// CHECK-LABEL: func.func @multiple_catch
// CHECK-NOT: ecf.try
// CHECK: var.global.read @__ecf_exception_tag
// CHECK: arith.cmpi eq
// CHECK: cf.cond_br
// CHECK: arith.cmpi eq
// CHECK: cf.cond_br
func.func @multiple_catch(%val: i32) {
  ecf.try {
    ecf.throw @ExcA(%val : i32)
  } catch @ExcA(%a: i32) {
    ecf.yield
  } catch @ExcB(%b: i32) {
    ecf.yield
  }
  return
}

// Otherwise handler: catches any unmatched exception.
// CHECK-LABEL: func.func @with_otherwise
// CHECK-NOT: ecf.try
// CHECK: var.global.write @__ecf_have_exception
func.func @with_otherwise(%val: i32) {
  ecf.try {
    ecf.throw @Exc(%val : i32)
  } catch @Exc(%e: i32) {
    ecf.yield
  } otherwise {
    ecf.yield
  }
  return
}

// Try with results: body and handler both yield values.
// CHECK-LABEL: func.func @try_with_results
// CHECK-NOT: ecf.try
// CHECK: return
func.func @try_with_results(%val: i32) -> i32 {
  %r = ecf.try -> (i32) {
    %c = arith.constant 42 : i32
    ecf.yield %c : i32
  } catch @Exc(%e: i32) {
    ecf.yield %e : i32
  }
  return %r : i32
}

// Guard after call to a may-throw function: thrower contains ecf.throw
// so the analysis marks it as may-throw. The guard checks have_exception
// after the call.
// CHECK-LABEL: func.func @guard_after_call
// CHECK-NOT: ecf.try
// CHECK: call @thrower
// CHECK-NEXT: var.global.read @__ecf_have_exception
// CHECK-NEXT: cf.cond_br
func.func @guard_after_call() {
  ecf.try {
    func.call @thrower() : () -> ()
    ecf.yield
  } catch @Exc(%e: i32) {
    ecf.yield
  }
  return
}

func.func @thrower() {
  %c = arith.constant 0 : i32
  ecf.throw @Exc(%c : i32)
}

// No guard after call to a non-throwing function.
// CHECK-LABEL: func.func @no_guard_non_throwing
// CHECK: call @pure_fn
// CHECK-NEXT: return
func.func @no_guard_non_throwing() {
  func.call @pure_fn() : () -> ()
  return
}

func.func @pure_fn() {
  return
}

// Top-level throw (not inside any try): sets globals and returns.
// CHECK-LABEL: func.func @top_level_throw
// CHECK: var.global.write @__ecf_have_exception
// CHECK: var.global.write @__ecf_exception_tag
// CHECK: var.global.write @__ecf_payload_Exc
// CHECK: cf.br
func.func @top_level_throw(%val: i32) {
  ecf.throw @Exc(%val : i32)
}

// Control flow in try body.
// CHECK-LABEL: func.func @control_flow_in_body
// CHECK-NOT: ecf.try
// CHECK: cf.cond_br
func.func @control_flow_in_body(%cond: i1, %val: i32) {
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

// Nested try: inner exception handled, outer continues.
// CHECK-LABEL: func.func @nested_try
// CHECK-NOT: ecf.try
// CHECK-NOT: ecf.throw
func.func @nested_try(%val: i32) {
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

// --- Edge cases ---

// Try with only otherwise (no named catch handlers).
// CHECK-LABEL: func.func @only_otherwise
// CHECK-NOT: ecf.try
// CHECK: var.global.write @__ecf_have_exception
func.func @only_otherwise(%val: i32) {
  ecf.try {
    ecf.throw @Exc(%val : i32)
  } otherwise {
    ecf.yield
  }
  return
}

// Handler uses the payload value.
// CHECK-LABEL: func.func @handler_uses_payload
// CHECK-NOT: ecf.try
// CHECK: var.global.read @__ecf_payload_Exc
// CHECK: call @use_i32
func.func @handler_uses_payload(%val: i32) {
  ecf.try {
    ecf.throw @Exc(%val : i32)
  } catch @Exc(%e: i32) {
    func.call @use_i32(%e) : (i32) -> ()
    ecf.yield
  }
  return
}

func.func private @use_i32(i32)

// Try with multiple results.
// CHECK-LABEL: func.func @try_multiple_results
// CHECK-NOT: ecf.try
// CHECK: return
func.func @try_multiple_results() -> (i32, i64) {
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

// Transitive may-throw: @caller calls @thrower which throws, so @caller
// is in the may-throw set. A try body calling @caller gets a guard.
// CHECK-LABEL: func.func @transitive_guard
// CHECK: call @caller
// CHECK-NEXT: var.global.read @__ecf_have_exception
// CHECK-NEXT: cf.cond_br
func.func @transitive_guard() {
  ecf.try {
    func.call @caller() : () -> ()
    ecf.yield
  } catch @Exc(%e: i32) {
    ecf.yield
  }
  return
}

func.func @caller() {
  func.call @thrower() : () -> ()
  return
}

// Multiple sequential calls in try body: each may-throw call gets a guard.
// CHECK-LABEL: func.func @multiple_guards
// CHECK: call @thrower
// CHECK-NEXT: var.global.read @__ecf_have_exception
// CHECK-NEXT: cf.cond_br
// CHECK: call @thrower
// CHECK-NEXT: var.global.read @__ecf_have_exception
// CHECK-NEXT: cf.cond_br
func.func @multiple_guards() {
  ecf.try {
    func.call @thrower() : () -> ()
    func.call @thrower() : () -> ()
    ecf.yield
  } catch @Exc(%e: i32) {
    ecf.yield
  }
  return
}

// Throw in catch handler re-throws to the enclosing (outer) try.
// CHECK-LABEL: func.func @rethrow_in_handler
// CHECK-NOT: ecf.try
// CHECK-NOT: ecf.throw
func.func @rethrow_in_handler(%val: i32) {
  ecf.try {
    ecf.try {
      ecf.throw @Inner(%val : i32)
    } catch @Inner(%e: i32) {
      ecf.throw @Outer(%e : i32)
    }
    ecf.yield
  } catch @Outer(%e2: i32) {
    ecf.yield
  }
  return
}

// Void function with top-level throw: function exit block returns void.
// CHECK-LABEL: func.func @void_top_level_throw
// CHECK: var.global.write @__ecf_have_exception
// CHECK: return
func.func @void_top_level_throw(%val: i32) {
  ecf.throw @Exc(%val : i32)
}

// Nested try where inner exception propagates to outer.
// The inner try catches @Inner but not @Outer, so throwing @Outer
// propagates to the outer try's dispatch.
// CHECK-LABEL: func.func @nested_propagation
// CHECK-NOT: ecf.try
// CHECK-NOT: ecf.throw
func.func @nested_propagation(%val: i32) {
  ecf.try {
    ecf.try {
      ecf.throw @Outer(%val : i32)
    } catch @Inner(%e: i32) {
      ecf.yield
    }
    ecf.yield
  } catch @Outer(%e2: i32) {
    ecf.yield
  }
  return
}

// Try body with a mix of throwing calls and pure calls: only throwing
// calls get guards.
// CHECK-LABEL: func.func @mixed_calls
// CHECK: call @pure_fn
// CHECK-NOT: var.global.read @__ecf_have_exception
// CHECK: call @thrower
// CHECK-NEXT: var.global.read @__ecf_have_exception
// CHECK-NEXT: cf.cond_br
func.func @mixed_calls() {
  ecf.try {
    func.call @pure_fn() : () -> ()
    func.call @thrower() : () -> ()
    ecf.yield
  } catch @Exc(%e: i32) {
    ecf.yield
  }
  return
}

// Code after try continues normally.
// CHECK-LABEL: func.func @code_after_try
// CHECK-NOT: ecf.try
// CHECK: call @pure_fn
// CHECK: return
func.func @code_after_try(%val: i32) {
  ecf.try {
    ecf.yield
  } catch @Exc(%e: i32) {
    ecf.yield
  }
  func.call @pure_fn() : () -> ()
  return
}

// Throwing call AFTER a nested try in the outer body: the call is in a
// continuation block created by the nested try's splitBlock. It must
// still get a guard targeting the outer dispatch.
// CHECK-LABEL: func.func @call_after_nested_try
// CHECK-NOT: ecf.try
// CHECK: call @thrower
// CHECK-NEXT: var.global.read @__ecf_have_exception
// CHECK-NEXT: cf.cond_br
func.func @call_after_nested_try(%val: i32) {
  ecf.try {
    ecf.try {
      ecf.throw @Inner(%val : i32)
    } catch @Inner(%e: i32) {
      ecf.yield
    }
    func.call @thrower() : () -> ()
    ecf.yield
  } catch @Exc(%e2: i32) {
    ecf.yield
  }
  return
}

// Sequential try blocks in the same function: both are lowered.
// CHECK-LABEL: func.func @sequential_tries
// CHECK-NOT: ecf.try
// CHECK-NOT: ecf.throw
// CHECK: return
func.func @sequential_tries(%val: i32) {
  ecf.try {
    ecf.throw @Exc(%val : i32)
  } catch @Exc(%e: i32) {
    ecf.yield
  }
  ecf.try {
    ecf.throw @Exc(%val : i32)
  } catch @Exc(%e: i32) {
    ecf.yield
  }
  return
}

// Try inside a catch handler.
// CHECK-LABEL: func.func @try_in_handler
// CHECK-NOT: ecf.try
// CHECK-NOT: ecf.throw
func.func @try_in_handler(%val: i32) {
  ecf.try {
    ecf.throw @Exc(%val : i32)
  } catch @Exc(%e: i32) {
    ecf.try {
      ecf.throw @Inner(%e : i32)
    } catch @Inner(%e2: i32) {
      ecf.yield
    }
    ecf.yield
  }
  return
}

// Guard in handler: a may-throw call inside a catch handler gets a guard
// targeting the propagation target (function exit), not the current try's
// dispatch.
// CHECK-LABEL: func.func @guard_in_handler
// CHECK-NOT: ecf.try
// CHECK: var.global.read @__ecf_payload_Exc
// CHECK: call @thrower
// CHECK-NEXT: var.global.read @__ecf_have_exception
// CHECK-NEXT: cf.cond_br
func.func @guard_in_handler() {
  ecf.try {
    func.call @thrower() : () -> ()
    ecf.yield
  } catch @Exc(%e: i32) {
    func.call @thrower() : () -> ()
    ecf.yield
  }
  return
}

// Try with results where the handler yields the caught payload as the result.
// The payload read flows through a block argument to the continuation.
// CHECK-LABEL: func.func @result_from_payload
// CHECK-NOT: ecf.try
// CHECK: var.global.read @__ecf_payload_Exc : i32
func.func @result_from_payload() -> i32 {
  %r = ecf.try -> (i32) {
    func.call @thrower() : () -> ()
    %c = arith.constant 0 : i32
    ecf.yield %c : i32
  } catch @Exc(%e: i32) {
    ecf.yield %e : i32
  }
  return %r : i32
}
