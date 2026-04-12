// RUN: %sl-opt --hw-to-emitc %s | FileCheck %s

// Type declarations should appear at the top.
// CHECK: emitc.include <"stdint.h">
// CHECK: emitc.include <"stdbool.h">
// CHECK-DAG: emitc.verbatim "typedef struct { int32_t x; int64_t y; } sl_s_x_i32_y_i64;"
// CHECK-DAG: emitc.verbatim "typedef struct { int32_t v[3]; } sl_a3xi32;"
// CHECK-DAG: emitc.verbatim "typedef struct { int32_t x; } sl_s_x_i32;"
// CHECK-DAG: emitc.verbatim "typedef struct { bool a; bool b; } sl_s_a_i1_b_i1;"
// CHECK-DAG: emitc.verbatim "typedef struct { int32_t v[2]; } sl_a2xi32;"
// CHECK-DAG: emitc.verbatim "typedef struct { sl_a2xi32 vals; } sl_s_vals_a2xi32;"

// struct_create: build a struct from field values.
// CHECK-LABEL: func.func @struct_create
// CHECK-SAME: (%[[A:.*]]: i32, %[[B:.*]]: i64) -> !emitc.opaque<"sl_s_x_i32_y_i64">
// CHECK: %[[VAR:.*]] = "emitc.variable"() <{value = #emitc.opaque<"">}> : () -> !emitc.lvalue<!emitc.opaque<"sl_s_x_i32_y_i64">>
// CHECK: %[[MX:.*]] = "emitc.member"(%[[VAR]]) <{member = "x"}> : (!emitc.lvalue<!emitc.opaque<"sl_s_x_i32_y_i64">>) -> !emitc.lvalue<i32>
// CHECK: emitc.assign %[[A]] : i32 to %[[MX]] : <i32>
// CHECK: %[[MY:.*]] = "emitc.member"(%[[VAR]]) <{member = "y"}> : (!emitc.lvalue<!emitc.opaque<"sl_s_x_i32_y_i64">>) -> !emitc.lvalue<i64>
// CHECK: emitc.assign %[[B]] : i64 to %[[MY]] : <i64>
// CHECK: %[[RES:.*]] = emitc.load %[[VAR]] : <!emitc.opaque<"sl_s_x_i32_y_i64">>
// CHECK: return %[[RES]]
func.func @struct_create(%a: i32, %b: i64) -> !hw.struct<x: i32, y: i64> {
  %s = hw.struct_create (%a, %b) : !hw.struct<x: i32, y: i64>
  return %s : !hw.struct<x: i32, y: i64>
}

// struct_extract: read a field from a struct.
// CHECK-LABEL: func.func @struct_extract
// CHECK-SAME: (%[[S:.*]]: !emitc.opaque<"sl_s_x_i32_y_i64">)
// CHECK: %[[VAR:.*]] = "emitc.variable"()
// CHECK: emitc.assign %[[S]] {{.*}} to %[[VAR]]
// CHECK: %[[MX:.*]] = "emitc.member"(%[[VAR]]) <{member = "x"}>
// CHECK: %[[RES:.*]] = emitc.load %[[MX]] : <i32>
// CHECK: return %[[RES]]
func.func @struct_extract(%s: !hw.struct<x: i32, y: i64>) -> i32 {
  %x = hw.struct_extract %s["x"] : !hw.struct<x: i32, y: i64>
  return %x : i32
}

// struct_inject: update a single field in a struct.
// CHECK-LABEL: func.func @struct_inject
// CHECK-SAME: (%[[S:.*]]: !emitc.opaque<"sl_s_x_i32_y_i64">, %[[V:.*]]: i32)
// CHECK: %[[VAR:.*]] = "emitc.variable"()
// CHECK: emitc.assign %[[S]] {{.*}} to %[[VAR]]
// CHECK: %[[MX:.*]] = "emitc.member"(%[[VAR]]) <{member = "x"}>
// CHECK: emitc.assign %[[V]] : i32 to %[[MX]] : <i32>
// CHECK: %[[RES:.*]] = emitc.load %[[VAR]] : <!emitc.opaque<"sl_s_x_i32_y_i64">>
// CHECK: return %[[RES]]
func.func @struct_inject(%s: !hw.struct<x: i32, y: i64>, %v: i32) -> !hw.struct<x: i32, y: i64> {
  %new = hw.struct_inject %s["x"], %v : !hw.struct<x: i32, y: i64>
  return %new : !hw.struct<x: i32, y: i64>
}

// struct_explode: extract all fields from a struct.
// CHECK-LABEL: func.func @struct_explode
// CHECK-SAME: (%[[S:.*]]: !emitc.opaque<"sl_s_x_i32_y_i64">)
// CHECK: %[[VAR:.*]] = "emitc.variable"()
// CHECK: emitc.assign %[[S]] {{.*}} to %[[VAR]]
// CHECK: %[[MX:.*]] = "emitc.member"(%[[VAR]]) <{member = "x"}>
// CHECK: %[[X:.*]] = emitc.load %[[MX]] : <i32>
// CHECK: %[[MY:.*]] = "emitc.member"(%[[VAR]]) <{member = "y"}>
// CHECK: %[[Y:.*]] = emitc.load %[[MY]] : <i64>
// CHECK: return %[[X]], %[[Y]]
func.func @struct_explode(%s: !hw.struct<x: i32, y: i64>) -> (i32, i64) {
  %x, %y = hw.struct_explode %s : !hw.struct<x: i32, y: i64>
  return %x, %y : i32, i64
}

// array_create: build an array from elements.
// CHECK-LABEL: func.func @array_create
// CHECK-SAME: (%[[A:.*]]: i32, %[[B:.*]]: i32, %[[C:.*]]: i32) -> !emitc.opaque<"sl_a3xi32">
// CHECK: %[[VAR:.*]] = "emitc.variable"()
// CHECK: "emitc.member"(%[[VAR]]) <{member = "v"}>
// CHECK: %[[RES:.*]] = emitc.load %[[VAR]] : <!emitc.opaque<"sl_a3xi32">>
// CHECK: return %[[RES]]
func.func @array_create(%a: i32, %b: i32, %c: i32) -> !hw.array<3xi32> {
  %arr = hw.array_create %a, %b, %c : i32
  return %arr : !hw.array<3xi32>
}

// array_get: extract an element from an array (non-standard i2 index widened).
// CHECK-LABEL: func.func @array_get
// CHECK-SAME: (%[[ARR:.*]]: !emitc.opaque<"sl_a3xi32">, %[[IDX:.*]]: i2)
// CHECK: %[[VAR:.*]] = "emitc.variable"()
// CHECK: emitc.assign %[[ARR]] {{.*}} to %[[VAR]]
// CHECK: %[[V:.*]] = "emitc.member"(%[[VAR]]) <{member = "v"}>
// CHECK: %[[WIDX:.*]] = arith.extui %[[IDX]] : i2 to i32
// CHECK: %[[ELEM:.*]] = emitc.subscript %[[V]][%[[WIDX]]]
// CHECK: %[[RES:.*]] = emitc.load %[[ELEM]]
// CHECK: return %[[RES]]
func.func @array_get(%arr: !hw.array<3xi32>, %idx: i2) -> i32 {
  %elem = hw.array_get %arr[%idx] : !hw.array<3xi32>, i2
  return %elem : i32
}

// array_inject: update one element in an array.
// CHECK-LABEL: func.func @array_inject
// CHECK-SAME: (%[[ARR:.*]]: !emitc.opaque<"sl_a3xi32">, %[[IDX:.*]]: i2, %[[VAL:.*]]: i32)
// CHECK: %[[VAR:.*]] = "emitc.variable"()
// CHECK: emitc.assign %[[ARR]] {{.*}} to %[[VAR]]
// CHECK: %[[V:.*]] = "emitc.member"(%[[VAR]]) <{member = "v"}>
// CHECK: %[[WIDX:.*]] = arith.extui %[[IDX]] : i2 to i32
// CHECK: %[[ELEM:.*]] = emitc.subscript %[[V]][%[[WIDX]]]
// CHECK: emitc.assign %[[VAL]] : i32 to %[[ELEM]]
// CHECK: %[[RES:.*]] = emitc.load %[[VAR]] : <!emitc.opaque<"sl_a3xi32">>
// CHECK: return %[[RES]]
func.func @array_inject(%arr: !hw.array<3xi32>, %idx: i2, %val: i32) -> !hw.array<3xi32> {
  %new = hw.array_inject %arr[%idx], %val : !hw.array<3xi32>, i2
  return %new : !hw.array<3xi32>
}

// aggregate_constant for a struct.
// CHECK-LABEL: func.func @aggregate_constant_struct
// CHECK: "emitc.constant"() <{value = #emitc.opaque<"((sl_s_x_i32_y_i64){.x = 42, .y = 100})">}>
func.func @aggregate_constant_struct() -> !hw.struct<x: i32, y: i64> {
  %c = hw.aggregate_constant [42 : i32, 100 : i64] : !hw.struct<x: i32, y: i64>
  return %c : !hw.struct<x: i32, y: i64>
}

// aggregate_constant for an array.
// CHECK-LABEL: func.func @aggregate_constant_array
// CHECK: "emitc.constant"() <{value = #emitc.opaque<"((sl_a3xi32){.v = {1, 2, 3}})">}>
func.func @aggregate_constant_array() -> !hw.array<3xi32> {
  %c = hw.aggregate_constant [1 : i32, 2 : i32, 3 : i32] : !hw.array<3xi32>
  return %c : !hw.array<3xi32>
}

// Chained create + extract: the extract's input has already been converted.
// CHECK-LABEL: func.func @chained_create_extract
// CHECK-NOT: hw.struct_create
// CHECK-NOT: hw.struct_extract
// CHECK: return %{{.*}} : i32
func.func @chained_create_extract(%a: i32, %b: i64) -> i32 {
  %s = hw.struct_create (%a, %b) : !hw.struct<x: i32, y: i64>
  %x = hw.struct_extract %s["x"] : !hw.struct<x: i32, y: i64>
  return %x : i32
}

// Nested struct: extract through two levels.
// CHECK-LABEL: func.func @nested_struct
// CHECK: "emitc.member"({{.*}}) <{member = "inner"}>
// CHECK: "emitc.member"({{.*}}) <{member = "x"}>
// CHECK: return %{{.*}} : i32
func.func @nested_struct(%s: !hw.struct<inner: !hw.struct<x: i32>>) -> i32 {
  %inner = hw.struct_extract %s["inner"] : !hw.struct<inner: !hw.struct<x: i32>>
  %x = hw.struct_extract %inner["x"] : !hw.struct<x: i32>
  return %x : i32
}

// Struct with i1 (boolean) fields.
// CHECK-LABEL: func.func @bool_struct
// CHECK-SAME: (%[[A:.*]]: i1, %[[B:.*]]: i1) -> !emitc.opaque<"sl_s_a_i1_b_i1">
// CHECK: "emitc.member"({{.*}}) <{member = "a"}> : ({{.*}}) -> !emitc.lvalue<i1>
// CHECK: "emitc.member"({{.*}}) <{member = "b"}> : ({{.*}}) -> !emitc.lvalue<i1>
func.func @bool_struct(%a: i1, %b: i1) -> !hw.struct<a: i1, b: i1> {
  %s = hw.struct_create (%a, %b) : !hw.struct<a: i1, b: i1>
  return %s : !hw.struct<a: i1, b: i1>
}

// Single-field struct.
// CHECK-LABEL: func.func @single_field_struct
// CHECK: "emitc.member"({{.*}}) <{member = "x"}>
// CHECK: return %{{.*}} : i32
func.func @single_field_struct(%v: i32) -> i32 {
  %s = hw.struct_create (%v) : !hw.struct<x: i32>
  %x = hw.struct_extract %s["x"] : !hw.struct<x: i32>
  return %x : i32
}

// Array of structs: get element then extract field.
// CHECK-LABEL: func.func @array_of_struct
// CHECK: "emitc.member"({{.*}}) <{member = "v"}> : ({{.*}}) -> !emitc.array<2x!emitc.opaque<"sl_s_x_i32">>
// CHECK: emitc.subscript
// CHECK: "emitc.member"({{.*}}) <{member = "x"}>
// CHECK: return %{{.*}} : i32
func.func @array_of_struct(%arr: !hw.array<2 x !hw.struct<x: i32>>, %idx: i1) -> i32 {
  %s = hw.array_get %arr[%idx] : !hw.array<2 x !hw.struct<x: i32>>, i1
  %x = hw.struct_extract %s["x"] : !hw.struct<x: i32>
  return %x : i32
}

// Two-element array: i1 index passes through without widening.
// CHECK-LABEL: func.func @array_i1_index
// CHECK-NOT: arith.extui
// CHECK: emitc.subscript %{{.*}}[%{{.*}}] : (!emitc.array<2xi32>, i1)
func.func @array_i1_index(%arr: !hw.array<2xi32>, %idx: i1) -> i32 {
  %elem = hw.array_get %arr[%idx] : !hw.array<2xi32>, i1
  return %elem : i32
}

// Nested aggregate constant (struct containing struct).
// CHECK-LABEL: func.func @nested_agg_constant
// CHECK: "emitc.constant"() <{value = #emitc.opaque<"((sl_s_inner_s_x_i32){.inner = ((sl_s_x_i32){.x = 42})})">}>
func.func @nested_agg_constant() -> !hw.struct<inner: !hw.struct<x: i32>> {
  %c = hw.aggregate_constant [[42 : i32]] : !hw.struct<inner: !hw.struct<x: i32>>
  return %c : !hw.struct<inner: !hw.struct<x: i32>>
}

// Struct with array field.
// CHECK-LABEL: func.func @struct_with_array
// CHECK: "emitc.member"({{.*}}) <{member = "vals"}>
func.func @struct_with_array(%s: !hw.struct<vals: !hw.array<2 x i32>>) -> !hw.array<2 x i32> {
  %arr = hw.struct_extract %s["vals"] : !hw.struct<vals: !hw.array<2 x i32>>
  return %arr : !hw.array<2 x i32>
}

// func.call returning a struct: the call result type is converted.
// CHECK-LABEL: func.func @call_returns_struct
// CHECK: %[[S:.*]] = call @make_struct() : () -> !emitc.opaque<"sl_s_x_i32_y_i64">
// CHECK: emitc.assign %[[S]] : !emitc.opaque<"sl_s_x_i32_y_i64">
// CHECK: return %{{.*}} : i32
func.func private @make_struct() -> !hw.struct<x: i32, y: i64>
func.func @call_returns_struct() -> i32 {
  %s = func.call @make_struct() : () -> !hw.struct<x: i32, y: i64>
  %x = hw.struct_extract %s["x"] : !hw.struct<x: i32, y: i64>
  return %x : i32
}

// struct_inject with an aggregate new value.
// CHECK-LABEL: func.func @inject_aggregate
// CHECK-SAME: (%{{.*}}: !emitc.opaque<"sl_s_outer_s_x_i32">, %[[INNER:.*]]: !emitc.opaque<"sl_s_x_i32">)
// CHECK: "emitc.member"({{.*}}) <{member = "outer"}> : ({{.*}}) -> !emitc.lvalue<!emitc.opaque<"sl_s_x_i32">>
// CHECK: emitc.assign %[[INNER]] : !emitc.opaque<"sl_s_x_i32">
func.func @inject_aggregate(%s: !hw.struct<outer: !hw.struct<x: i32>>,
                             %inner: !hw.struct<x: i32>) -> !hw.struct<outer: !hw.struct<x: i32>> {
  %new = hw.struct_inject %s["outer"], %inner : !hw.struct<outer: !hw.struct<x: i32>>
  return %new : !hw.struct<outer: !hw.struct<x: i32>>
}

// No HW ops: pass is a no-op (no crash, no includes/typedefs for this func).
// CHECK-LABEL: func.func @no_hw_ops
// CHECK-NEXT: return
func.func @no_hw_ops(%a: i32) -> i32 {
  return %a : i32
}

// Verify no HW aggregate ops remain.
// CHECK-NOT: hw.struct_create
// CHECK-NOT: hw.struct_extract
// CHECK-NOT: hw.struct_inject
// CHECK-NOT: hw.struct_explode
// CHECK-NOT: hw.array_create
// CHECK-NOT: hw.array_get
// CHECK-NOT: hw.array_inject
// CHECK-NOT: hw.aggregate_constant
