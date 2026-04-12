// RUN: %sl-opt --var-global-sroa %s | FileCheck %s

// Private struct global -- should be decomposed into per-field globals.
// CHECK-NOT: var.global private @PSTATE
// CHECK-DAG: var.global private @PSTATE.N : i1
// CHECK-DAG: var.global private @PSTATE.Z : i1
// CHECK-DAG: var.global private @PSTATE.C : i1
// CHECK-DAG: var.global private @PSTATE.V : i1
var.global private @PSTATE : !hw.struct<"N": i1, "Z": i1, "C": i1, "V": i1>

// CHECK-LABEL: func.func @read_pstate
func.func @read_pstate() -> !hw.struct<"N": i1, "Z": i1, "C": i1, "V": i1> {
  // CHECK-DAG: %[[N:.+]] = var.global.read @PSTATE.N : i1
  // CHECK-DAG: %[[Z:.+]] = var.global.read @PSTATE.Z : i1
  // CHECK-DAG: %[[C:.+]] = var.global.read @PSTATE.C : i1
  // CHECK-DAG: %[[V:.+]] = var.global.read @PSTATE.V : i1
  // CHECK: %[[S:.+]] = hw.struct_create (%[[N]], %[[Z]], %[[C]], %[[V]])
  // CHECK: return %[[S]]
  %v = var.global.read @PSTATE : !hw.struct<"N": i1, "Z": i1, "C": i1, "V": i1>
  return %v : !hw.struct<"N": i1, "Z": i1, "C": i1, "V": i1>
}

// CHECK-LABEL: func.func @write_pstate
func.func @write_pstate(%arg0: !hw.struct<"N": i1, "Z": i1, "C": i1, "V": i1>) {
  // CHECK: %[[N:.+]] = hw.struct_extract %arg0["N"]
  // CHECK: %[[Z:.+]] = hw.struct_extract %arg0["Z"]
  // CHECK: %[[C:.+]] = hw.struct_extract %arg0["C"]
  // CHECK: %[[V:.+]] = hw.struct_extract %arg0["V"]
  // CHECK: var.global.write @PSTATE.N, %[[N]] : i1
  // CHECK: var.global.write @PSTATE.Z, %[[Z]] : i1
  // CHECK: var.global.write @PSTATE.C, %[[C]] : i1
  // CHECK: var.global.write @PSTATE.V, %[[V]] : i1
  var.global.write @PSTATE, %arg0 : !hw.struct<"N": i1, "Z": i1, "C": i1, "V": i1>
  return
}

// Public struct global -- should NOT be decomposed.
// CHECK: var.global @public_struct : !hw.struct<a: i32, b: i32>
var.global @public_struct : !hw.struct<"a": i32, "b": i32>

// CHECK-LABEL: func.func @read_public
func.func @read_public() -> !hw.struct<"a": i32, "b": i32> {
  // CHECK: var.global.read @public_struct
  %v = var.global.read @public_struct : !hw.struct<"a": i32, "b": i32>
  return %v : !hw.struct<"a": i32, "b": i32>
}

// Private non-struct global -- should NOT be decomposed.
// CHECK: var.global private @scalar : i32
var.global private @scalar : i32

// Private struct global with initializer -- should be decomposed, each field
// gets its own initializer.
// CHECK-NOT: var.global private @initialized
// CHECK-DAG: var.global private @initialized.x : i32
// CHECK-DAG: var.global private @initialized.y : i32
var.global private @initialized : !hw.struct<"x": i32, "y": i32> = {
  %a = arith.constant 1 : i32
  %b = arith.constant 2 : i32
  %s = hw.struct_create (%a, %b) : !hw.struct<"x": i32, "y": i32>
  var.yield %s : !hw.struct<"x": i32, "y": i32>
}

// CHECK-LABEL: func.func @read_initialized
func.func @read_initialized() -> !hw.struct<"x": i32, "y": i32> {
  // CHECK-DAG: var.global.read @initialized.x : i32
  // CHECK-DAG: var.global.read @initialized.y : i32
  // CHECK: hw.struct_create
  %v = var.global.read @initialized : !hw.struct<"x": i32, "y": i32>
  return %v : !hw.struct<"x": i32, "y": i32>
}
