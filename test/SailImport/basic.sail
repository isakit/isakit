// RUN: %sail --memo-z3-path %t.z3 --isakit -o %t.msgpack %s
// RUN: isakit-import %t.msgpack --root run --root store --root make --root ident | FileCheck %s
// REQUIRES: sail

default Order dec

$include <prelude.sail>

// A union is a structure of its tag and the payload of each constructor.
union op = {
  Add : (bits(8), bits(8)),
  Neg : bits(8),
  Nop : unit,
}

register R : bits(8)

// CHECK-LABEL: func.func @run(%arg0: !hw.struct<tag: !isa.enum<"op", ["Add", "Neg", "Nop"]>, Add: !hw.struct<"0": !ap.bits, "1": !ap.bits>, Neg: !ap.bits, Nop: !hw.struct<>> {isa.name = "o"}) -> !ap.bits
// CHECK: %[[TAG:.*]] = hw.struct_extract %arg0["tag"]
// CHECK: %[[ADD:.*]] = isa.enum.constant "Add"
// CHECK: %[[IS:.*]] = isa.enum.eq %[[TAG]], %[[ADD]]
// CHECK: cf.cond_br %[[IS]]
// CHECK: hw.struct_extract %arg0["Add"]
// CHECK: ap.bits.add
// CHECK: isa.unreachable "match failure" UNR
val run : op -> bits(8)
function run(o) =
  match o {
    Add(a, b) => a + b,
    Neg(a) => not_vec(a),
    Nop() => R,
  }

// CHECK-LABEL: func.func @store(%arg0: !ap.bits {isa.name = "x"}) -> !hw.struct<> attributes {isa.arguments = @store.arguments}
// CHECK: %[[SUM:.*]] = ap.bits.add %arg0
// CHECK: %[[REF:.*]] = var.global.ref @R
// CHECK: var.store %[[SUM]], %[[REF]]
val store : bits(8) -> unit
function store(x) = {
  R = x + 0x01
}

// The inactive payloads of a constructed union are poison.
// CHECK-LABEL: func.func @make
// CHECK-DAG: %[[UNIT:.*]] = ub.poison : !hw.struct<>
// CHECK-DAG: %[[PAIR:.*]] = ub.poison : !hw.struct<"0": !ap.bits, "1": !ap.bits>
// CHECK: %[[NEG:.*]] = isa.enum.constant "Neg"
// CHECK: hw.struct_create (%[[NEG]], %[[PAIR]], %arg0, %[[UNIT]])

// A platform function whose result type an argument determines returns.
// CHECK-LABEL: func.func @ident(
// CHECK: func.func private @"platform_id-<!ap.bits>"(!ap.bits) -> !ap.bits attributes {isa.override = "impdef"}{{$}}

// A register is state with an unspecified initial value of its width.
// CHECK: var.global var @R : !ap.bits {
// CHECK-NEXT: %[[W:.*]] = ap.int.constant 8
// CHECK-NEXT: %[[V:.*]] = isa.arbitrary(%[[W]]) : !ap.bits
// CHECK-NEXT: var.yield %[[V]]

// A root that takes arguments has a function that returns an unspecified
// value of each of them with the shape of its type.
// CHECK-LABEL: func.func private @store.arguments() -> !ap.bits {
// CHECK-NEXT: %[[W:.*]] = ap.int.constant 8
// CHECK-NEXT: %[[V:.*]] = isa.arbitrary(%[[W]]) : !ap.bits
// CHECK-NEXT: return %[[V]]
val make : bits(8) -> op
function make(x) = if x == 0x00 then Nop() else Neg(x)

val platform_id = pure "platform_id" : forall ('a : Type). 'a -> 'a

val ident : bits(8) -> bits(8)
function ident(x) = platform_id(x)
