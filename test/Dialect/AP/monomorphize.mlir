// RUN: %sl-opt --ap-monomorphize %s | FileCheck %s

// Basic: specialize a function on a single constant ap.int argument.
func.func @add_width(%a: !ap.bits, %w: !ap.int) -> !ap.bits {
  %idx = ap.to_index %w : !ap.int -> index
  %r = ap.bits.constrain %a, %idx : !ap.bits
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @call_add_width
func.func @call_add_width(%a: !ap.bits) -> !ap.bits {
  %c32 = ap.constant 32 : !ap.int
  // CHECK: call @add_width$32(%{{.*}}) : (!ap.bits) -> !ap.bits
  %r = func.call @add_width(%a, %c32) : (!ap.bits, !ap.int) -> !ap.bits
  return %r : !ap.bits
}

// Multiple constant args.
func.func @two_params(%x: !ap.bits, %w: !ap.int, %n: !ap.int) -> !ap.bits {
  %idx = ap.to_index %w : !ap.int -> index
  %idx2 = ap.to_index %n : !ap.int -> index
  %a = ap.bits.constrain %x, %idx : !ap.bits
  %r = ap.bits.extract %a, %idx2, %idx : !ap.bits
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @call_two_params
func.func @call_two_params(%x: !ap.bits) -> !ap.bits {
  %c32 = ap.constant 32 : !ap.int
  %c4 = ap.constant 4 : !ap.int
  // CHECK: call @two_params$32_4(%{{.*}}) : (!ap.bits) -> !ap.bits
  %r = func.call @two_params(%x, %c32, %c4) : (!ap.bits, !ap.int, !ap.int) -> !ap.bits
  return %r : !ap.bits
}

// Deduplication: two call sites with same constants produce one clone.
// CHECK-LABEL: func.func @dedup_caller
func.func @dedup_caller(%a: !ap.bits, %b: !ap.bits) -> (!ap.bits, !ap.bits) {
  %c32 = ap.constant 32 : !ap.int
  // CHECK: call @add_width$32
  %r1 = func.call @add_width(%a, %c32) : (!ap.bits, !ap.int) -> !ap.bits
  // CHECK: call @add_width$32
  %r2 = func.call @add_width(%b, %c32) : (!ap.bits, !ap.int) -> !ap.bits
  return %r1, %r2 : !ap.bits, !ap.bits
}

// Mixed: only some args are constant.
func.func @mixed(%x: !ap.bits, %w: !ap.int, %y: !ap.bits) -> !ap.bits {
  %idx = ap.to_index %w : !ap.int -> index
  %a = ap.bits.constrain %x, %idx : !ap.bits
  %r = ap.bits.add %a, %y : !ap.bits
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @call_mixed
func.func @call_mixed(%x: !ap.bits, %y: !ap.bits) -> !ap.bits {
  %c8 = ap.constant 8 : !ap.int
  // CHECK: call @mixed$8(%{{.*}}, %{{.*}}) : (!ap.bits, !ap.bits) -> !ap.bits
  %r = func.call @mixed(%x, %c8, %y) : (!ap.bits, !ap.int, !ap.bits) -> !ap.bits
  return %r : !ap.bits
}

// No-op: no specializable args.
func.func @dynamic(%x: !ap.bits, %y: !ap.bits) -> !ap.bits {
  %r = ap.bits.add %x, %y : !ap.bits
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @call_dynamic
func.func @call_dynamic(%a: !ap.bits, %b: !ap.bits) -> !ap.bits {
  // CHECK: call @dynamic(%{{.*}}, %{{.*}}) : (!ap.bits, !ap.bits) -> !ap.bits
  %r = func.call @dynamic(%a, %b) : (!ap.bits, !ap.bits) -> !ap.bits
  return %r : !ap.bits
}

// Multiple different specializations of the same function.
// CHECK-LABEL: func.func @call_twice_different
func.func @call_twice_different(%a: !ap.bits, %b: !ap.bits) -> (!ap.bits, !ap.bits) {
  %c8 = ap.constant 8 : !ap.int
  %c16 = ap.constant 16 : !ap.int
  // CHECK: call @add_width$8
  %r1 = func.call @add_width(%a, %c8) : (!ap.bits, !ap.int) -> !ap.bits
  // CHECK: call @add_width$16
  %r2 = func.call @add_width(%b, %c16) : (!ap.bits, !ap.int) -> !ap.bits
  return %r1, %r2 : !ap.bits, !ap.bits
}

// Recursive function: clone calls itself, no infinite specialization.
func.func @recursive(%w: !ap.int, %x: !ap.bits, %n: !ap.int) -> !ap.bits {
  %c0 = ap.constant 0 : !ap.int
  %done = ap.cmpi eq, %n, %c0 : (!ap.int, !ap.int)
  %r = scf.if %done -> !ap.bits {
    scf.yield %x : !ap.bits
  } else {
    %c1 = ap.constant 1 : !ap.int
    %n1 = ap.subi %n, %c1 : (!ap.int, !ap.int) -> !ap.int
    %idx = ap.to_index %w : !ap.int -> index
    %z = ap.bits.zeros %idx : !ap.bits
    %y = ap.bits.add %x, %z : !ap.bits
    %rec = func.call @recursive(%w, %y, %n1) : (!ap.int, !ap.bits, !ap.int) -> !ap.bits
    scf.yield %rec : !ap.bits
  }
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @call_recursive
func.func @call_recursive(%x: !ap.bits, %n: !ap.int) -> !ap.bits {
  %c32 = ap.constant 32 : !ap.int
  // CHECK: call @recursive$32
  %r = func.call @recursive(%c32, %x, %n) : (!ap.int, !ap.bits, !ap.int) -> !ap.bits
  return %r : !ap.bits
}

// All args constant: produces a zero-parameter clone.
func.func @all_const(%a: !ap.int, %b: !ap.int) -> !ap.int {
  %r = ap.addi %a, %b : (!ap.int, !ap.int) -> !ap.int
  return %r : !ap.int
}

// CHECK-LABEL: func.func @call_all_const
func.func @call_all_const() -> !ap.int {
  %c3 = ap.constant 3 : !ap.int
  %c7 = ap.constant 7 : !ap.int
  // CHECK: call @all_const$3_7() : () -> !ap.int
  %r = func.call @all_const(%c3, %c7) : (!ap.int, !ap.int) -> !ap.int
  return %r : !ap.int
}

// Transitive specialization: caller passes constant to intermediate, which
// computes a value from it and passes that to a leaf function. The iterative
// canonicalization should fold the intermediate arithmetic so the leaf call
// also sees a constant.
func.func @leaf(%w: !ap.int, %x: !ap.bits) -> !ap.bits {
  %idx = ap.to_index %w : !ap.int -> index
  %r = ap.bits.constrain %x, %idx : !ap.bits
  return %r : !ap.bits
}

func.func @intermediate(%w: !ap.int, %x: !ap.bits) -> !ap.bits {
  %c2 = ap.constant 2 : !ap.int
  %half = ap.divi %w, %c2 : (!ap.int, !ap.int) -> !ap.int
  %r = func.call @leaf(%half, %x) : (!ap.int, !ap.bits) -> !ap.bits
  return %r : !ap.bits
}

// CHECK-LABEL: func.func @call_transitive
func.func @call_transitive(%x: !ap.bits) -> !ap.bits {
  %c64 = ap.constant 64 : !ap.int
  // CHECK: call @intermediate$64
  %r = func.call @intermediate(%c64, %x) : (!ap.int, !ap.bits) -> !ap.bits
  return %r : !ap.bits
}

// External function (declaration) is not specialized.
// CHECK-LABEL: func.func @call_external
// CHECK: call @external(
func.func private @external(!ap.int, !ap.bits) -> !ap.bits
func.func @call_external(%x: !ap.bits) -> !ap.bits {
  %c32 = ap.constant 32 : !ap.int
  %r = func.call @external(%c32, %x) : (!ap.int, !ap.bits) -> !ap.bits
  return %r : !ap.bits
}

// Specialized clones appear at end of module.

// CHECK-LABEL: func.func private @add_width$8
// CHECK-SAME: (%{{.*}}: !ap.bits) -> !ap.bits

// CHECK-LABEL: func.func private @add_width$16
// CHECK-SAME: (%{{.*}}: !ap.bits) -> !ap.bits

// CHECK-LABEL: func.func private @all_const$3_7
// CHECK-SAME: () -> !ap.int

// CHECK-LABEL: func.func private @mixed$8
// CHECK-SAME: (%{{.*}}: !ap.bits, %{{.*}}: !ap.bits) -> !ap.bits
// CHECK: arith.constant 8

// CHECK-LABEL: func.func private @add_width$32
// CHECK-SAME: (%{{.*}}: !ap.bits) -> !ap.bits
// CHECK: arith.constant 32

// CHECK-LABEL: func.func private @two_params$32_4
// CHECK-SAME: (%{{.*}}: !ap.bits) -> !ap.bits
// CHECK: arith.constant 32
// CHECK: arith.constant 4

// CHECK-LABEL: func.func private @recursive$32
// CHECK-SAME: (%{{.*}}: !ap.bits, %{{.*}}: !ap.int) -> !ap.bits
// CHECK: arith.constant 32
// CHECK: call @recursive$32

// CHECK-LABEL: func.func private @intermediate$64
// CHECK-SAME: (%{{.*}}: !ap.bits) -> !ap.bits
// CHECK: call @leaf$32

// Transitive: intermediate$64 computes 64/2=32, canonicalization folds it,
// so the inner call becomes leaf$32.
// CHECK-LABEL: func.func private @leaf$32
// CHECK-SAME: (%{{.*}}: !ap.bits) -> !ap.bits
// CHECK: arith.constant 32
