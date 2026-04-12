// RUN: %sl-opt --var-global-dse %s | FileCheck %s

// Private global with no reads -- should be removed along with its writes.
// CHECK-NOT: var.global private @dead
var.global private @dead : i32

// CHECK-LABEL: func.func @write_dead
// CHECK-NOT: var.global.write @dead
func.func @write_dead(%arg0: i32) {
  var.global.write @dead, %arg0 : i32
  return
}

// Private global that IS read -- should be kept.
// CHECK: var.global private @alive : i32
var.global private @alive : i32

// CHECK-LABEL: func.func @read_alive
// CHECK: var.global.read @alive
func.func @read_alive() -> i32 {
  %v = var.global.read @alive : i32
  return %v : i32
}

// CHECK-LABEL: func.func @write_alive
// CHECK: var.global.write @alive
func.func @write_alive(%arg0: i32) {
  var.global.write @alive, %arg0 : i32
  return
}

// Public global with no reads -- should NOT be removed (visible externally).
// CHECK: var.global @public_no_read : i32
var.global @public_no_read : i32

// CHECK-LABEL: func.func @write_public
// CHECK: var.global.write @public_no_read
func.func @write_public(%arg0: i32) {
  var.global.write @public_no_read, %arg0 : i32
  return
}

// Private global with no uses at all -- should be removed.
// CHECK-NOT: var.global private @unused
var.global private @unused : i64

// Private global with only writes from multiple functions -- should be removed.
// CHECK-NOT: var.global private @multi_write
var.global private @multi_write : i64

// CHECK-LABEL: func.func @write_multi_1
// CHECK-NOT: var.global.write @multi_write
func.func @write_multi_1(%arg0: i64) {
  var.global.write @multi_write, %arg0 : i64
  return
}

// CHECK-LABEL: func.func @write_multi_2
// CHECK-NOT: var.global.write @multi_write
func.func @write_multi_2(%arg0: i64) {
  var.global.write @multi_write, %arg0 : i64
  return
}
