// RUN: %sl-opt --var-global-to-local %s | FileCheck %s

// --- Basic: single function reads and writes a global ---

// CHECK-NOT: var.global private @counter
// CHECK-LABEL: func.func @increment
// CHECK-SAME: (%[[IN:.*]]: i32) -> (i32, i32)
// CHECK: var.local "counter" = %[[IN]]
// CHECK: var.local.read
// CHECK: var.local.write
// CHECK: var.local.read
// CHECK: return
var.global private @counter : i32

func.func @increment() -> i32 {
  %v = var.global.read @counter : i32
  %c1 = arith.constant 1 : i32
  %new = arith.addi %v, %c1 : i32
  var.global.write @counter, %new : i32
  return %new : i32
}

// --- Cross-function: caller calls callee that accesses a global ---

// CHECK-NOT: var.global private @state

// CHECK-LABEL: func.func @leaf
// CHECK-SAME: (%[[S:.*]]: i32) -> (i32, i32)
// CHECK: var.local "state" = %[[S]]

// CHECK-LABEL: func.func @caller
// CHECK-SAME: (%[[S2:.*]]: i32) -> (i32, i32)
// CHECK: var.local "state" = %[[S2]]
// CHECK: var.local.read
// CHECK: call @leaf
// CHECK: var.local.write
var.global private @state : i32

func.func @leaf() -> i32 {
  %v = var.global.read @state : i32
  return %v : i32
}

func.func @caller() -> i32 {
  %v = func.call @leaf() : () -> i32
  return %v : i32
}

// --- Multiple globals threaded through one function ---

// CHECK-NOT: var.global private @ga
// CHECK-NOT: var.global private @gb
// CHECK-LABEL: func.func @multi_global
// CHECK-SAME: (%[[A:.*]]: i32, %[[B:.*]]: i32) -> (i32, i32, i32)
// CHECK: var.local "ga" = %[[A]]
// CHECK: var.local "gb" = %[[B]]
var.global private @ga : i32
var.global private @gb : i32

func.func @multi_global() -> i32 {
  %va = var.global.read @ga : i32
  %vb = var.global.read @gb : i32
  %sum = arith.addi %va, %vb : i32
  var.global.write @ga, %sum : i32
  return %sum : i32
}

// --- Public global should NOT be touched ---

// CHECK: var.global @public_g : i32
// CHECK-LABEL: func.func @read_public() -> i32
// CHECK: var.global.read @public_g
var.global @public_g : i32

func.func @read_public() -> i32 {
  %v = var.global.read @public_g : i32
  return %v : i32
}

// --- Void function gets return values for globals ---

// CHECK-NOT: var.global private @flag
// CHECK-LABEL: func.func @set_flag
// CHECK-SAME: (%[[V:.*]]: i1, %[[F:.*]]: i1) -> i1
// CHECK: var.local "flag" = %[[F]]
// CHECK: var.local.write
// CHECK: var.local.read
// CHECK: return
var.global private @flag : i1

func.func @set_flag(%v: i1) {
  var.global.write @flag, %v : i1
  return
}

// --- 3-level transitive chain: top -> middle -> bottom ---

// CHECK-NOT: var.global private @deep

// CHECK-LABEL: func.func @bottom
// CHECK-SAME: i32) -> (i32, i32)
// CHECK: var.local "deep"

// CHECK-LABEL: func.func @middle
// CHECK-SAME: i32) -> (i32, i32)
// CHECK: var.local "deep"
// CHECK: call @bottom

// CHECK-LABEL: func.func @top
// CHECK-SAME: i32) -> (i32, i32)
// CHECK: var.local "deep"
// CHECK: call @middle
var.global private @deep : i32

func.func @bottom() -> i32 {
  %v = var.global.read @deep : i32
  return %v : i32
}

func.func @middle() -> i32 {
  %v = func.call @bottom() : () -> i32
  return %v : i32
}

func.func @top() -> i32 {
  %v = func.call @middle() : () -> i32
  return %v : i32
}

// --- Callee accesses subset of caller's globals ---

// CHECK-NOT: var.global private @x
// CHECK-NOT: var.global private @y

// CHECK-LABEL: func.func @reads_x(
// CHECK-SAME: i32) -> (i32, i32)
// CHECK: var.local "x"
// CHECK-NOT: var.local "y"

// CHECK-LABEL: func.func @reads_y(
// CHECK-SAME: i32) -> (i32, i32)
// CHECK-NOT: var.local "x"
// CHECK: var.local "y"

// CHECK-LABEL: func.func @calls_both(
// CHECK-SAME: i32, {{.*}}i32) -> (i32, i32, i32, i32)
// CHECK: var.local "x"
// CHECK: var.local "y"
// CHECK: call @reads_x
// CHECK: call @reads_y
var.global private @x : i32
var.global private @y : i32

func.func @reads_x() -> i32 {
  %v = var.global.read @x : i32
  return %v : i32
}

func.func @reads_y() -> i32 {
  %v = var.global.read @y : i32
  return %v : i32
}

func.func @calls_both() -> (i32, i32) {
  %a = func.call @reads_x() : () -> i32
  %b = func.call @reads_y() : () -> i32
  return %a, %b : i32, i32
}

// --- Function not accessing any global is unchanged ---

// CHECK-LABEL: func.func @untouched(%arg0: i32) -> i32
// CHECK-NOT: var.local
// CHECK: return
func.func @untouched(%arg0: i32) -> i32 {
  %c1 = arith.constant 1 : i32
  %r = arith.addi %arg0, %c1 : i32
  return %r : i32
}

// --- Sequential calls to same function thread state through ---

// CHECK-NOT: var.global private @seq

// CHECK-LABEL: func.func @inc_seq(
// CHECK-SAME: i32) -> (i32, i32)

// CHECK-LABEL: func.func @call_twice(
// CHECK-SAME: i32) -> (i32, i32)
// CHECK: call @inc_seq
// CHECK: var.local.write
// CHECK: var.local.read
// CHECK: call @inc_seq
// CHECK: var.local.write
var.global private @seq : i32

func.func @inc_seq() -> i32 {
  %v = var.global.read @seq : i32
  %c1 = arith.constant 1 : i32
  %new = arith.addi %v, %c1 : i32
  var.global.write @seq, %new : i32
  return %new : i32
}

func.func @call_twice() -> i32 {
  %a = func.call @inc_seq() : () -> i32
  %b = func.call @inc_seq() : () -> i32
  return %b : i32
}

// --- Self-recursive function ---

// CHECK-NOT: var.global private @rec
// CHECK-LABEL: func.func @recursive
// CHECK: var.local "rec"
// CHECK: var.local.read
// CHECK: call @recursive(
// CHECK: var.local.write
var.global private @rec : i32

func.func @recursive(%n: i32) -> i32 {
  %v = var.global.read @rec : i32
  %c1 = arith.constant 1 : i32
  %new = arith.addi %v, %c1 : i32
  var.global.write @rec, %new : i32
  %r = func.call @recursive(%n) : (i32) -> i32
  return %r : i32
}

// --- Multiple return points ---

// CHECK-NOT: var.global private @mret
// CHECK-LABEL: func.func @multi_ret
// CHECK: var.local "mret"
// CHECK: var.local.read
// CHECK: var.local.read
// CHECK: return
// CHECK: var.local.read
// CHECK: return
var.global private @mret : i32

func.func @multi_ret(%cond: i1) -> i32 {
  %v = var.global.read @mret : i32
  cf.cond_br %cond, ^a, ^b
^a:
  return %v : i32
^b:
  %c0 = arith.constant 0 : i32
  return %c0 : i32
}

// --- Write-only global ---

// CHECK-NOT: var.global private @wo
// CHECK-LABEL: func.func @write_only
// CHECK: var.local "wo"
// CHECK: var.local.write
// CHECK: var.local.read
// CHECK: return
var.global private @wo : i32

func.func @write_only(%v: i32) {
  var.global.write @wo, %v : i32
  return
}

// --- Mutual recursion ---

// CHECK-NOT: var.global private @mut
// CHECK-LABEL: func.func @ping
// CHECK: var.local "mut"
// CHECK: var.local.read
// CHECK: call @pong(
// CHECK: var.local.write

// CHECK-LABEL: func.func @pong
// CHECK: var.local "mut"
// CHECK: var.local.write
// CHECK: call @ping(
// CHECK: var.local.write
var.global private @mut : i32

func.func @ping(%n: i32) -> i32 {
  %v = var.global.read @mut : i32
  %r = func.call @pong(%n) : (i32) -> i32
  return %r : i32
}

func.func @pong(%n: i32) -> i32 {
  var.global.write @mut, %n : i32
  %r = func.call @ping(%n) : (i32) -> i32
  return %r : i32
}

// --- Direct access combined with transitive call to same global ---

// CHECK-NOT: var.global private @shared
// CHECK-LABEL: func.func @shared_leaf
// CHECK: var.local "shared"

// CHECK-LABEL: func.func @direct_and_call
// CHECK: var.local "shared"
// CHECK: var.local.read
// CHECK: call @shared_leaf(
// CHECK: var.local.write
// CHECK: var.local.write
var.global private @shared : i32

func.func @shared_leaf() -> i32 {
  %v = var.global.read @shared : i32
  return %v : i32
}

func.func @direct_and_call(%v: i32) -> i32 {
  %r = func.call @shared_leaf() : () -> i32
  var.global.write @shared, %v : i32
  return %r : i32
}

// --- Unused private global: erased with no other changes ---

// CHECK-NOT: var.global private @unused
var.global private @unused : i64
