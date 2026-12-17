// RUN: isakit-opt %s --split-input-file --verify-diagnostics

// expected-error @+1 {{initializer yields '!ap.bits' but the global has type '!ap.int'}}
var.global var @g : !ap.int {
  %0 = ap.bits.constant 0 : i1
  var.yield %0 : !ap.bits
}

// -----

var.global var @g : !ap.int {
  %0 = ap.int.constant 0
  var.yield %0 : !ap.int
}

func.func @wrong_type() {
  // expected-error @+1 {{has type '!var.ref<!ap.bits>' but the global has type '!ap.int'}}
  %0 = var.global.ref @g : !var.ref<!ap.bits>
  return
}

// -----

func.func @undefined() {
  // expected-error @+1 {{references an undefined global @missing}}
  %0 = var.global.ref @missing : !var.ref<!ap.int>
  return
}

// -----

// expected-error @+1 {{expects every initializer block to end in a terminator}}
var.global var @g : !ap.int {
  %0 = ap.int.constant 0
}

// -----

// expected-error @+1 {{expects the initializer to return through var.yield}}
var.global var @g : !ap.int {
  func.return
}

// -----

var.global constant @c : !ap.int {
  %0 = ap.int.constant 0
  var.yield %0 : !ap.int
}

func.func @store_constant(%x: !ap.int) {
  %r = var.global.ref @c : !var.ref<!ap.int>
  // expected-error @+1 {{stores to the constant global @c}}
  var.store %x, %r : !var.ref<!ap.int>
  return
}

// -----

var.global let @l : !ap.int {
  %0 = ap.int.constant 0
  var.yield %0 : !ap.int
}

func.func @store_let(%x: !ap.int) {
  %r = var.global.ref @l : !var.ref<!ap.int>
  // expected-error @+1 {{stores to the let global @l}}
  var.store %x, %r : !var.ref<!ap.int>
  return
}

// -----

var.global config @f : !ap.int {
  %0 = ap.int.constant 0
  var.yield %0 : !ap.int
}

func.func @store_config(%x: !ap.int) {
  %r = var.global.ref @f : !var.ref<!ap.int>
  // expected-error @+1 {{stores to the config global @f}}
  var.store %x, %r : !var.ref<!ap.int>
  return
}
