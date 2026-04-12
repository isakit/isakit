// RUN: %sl-opt --split-input-file --verify-diagnostics %s

// -----

func.func @read_type_mismatch(%arg0: i32) -> i64 {
  %x = var.local "x" = %arg0 : !var.ref<i32>
  // expected-error @+1 {{result type 'i64' must match ref inner type 'i32'}}
  %v = var.local.read %x : !var.ref<i32> -> i64
  return %v : i64
}

// -----

func.func @write_type_mismatch(%arg0: i32, %arg1: i64) {
  %x = var.local "x" = %arg0 : !var.ref<i32>
  // expected-error @+1 {{value type 'i64' must match ref inner type 'i32'}}
  var.local.write %x, %arg1 : !var.ref<i32>, i64
  return
}

// -----

func.func @yield_outside_global(%arg0: i32) {
  // expected-error @+1 {{'var.yield' op expects parent op 'var.global'}}
  var.yield %arg0 : i32
}

// -----

// expected-error @+1 {{yield type 'i64' must match global type 'i32'}}
var.global @bad_init : i32 = {
  %c = arith.constant 42 : i64
  var.yield %c : i64
}
