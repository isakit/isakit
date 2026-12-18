// RUN: %sail --memo-z3-path %t.z3 --isakit --isakit-dump %t.expected -o %t.msgpack %s
// RUN: isakit-sail-ast %t.msgpack > %t.out
// RUN: cmp %t.expected %t.out
// RUN: FileCheck %s < %t.out
// REQUIRES: sail

// CHECK: sail-ast 1 "{{[0-9.]+}}"

default Order dec

// CHECK: (DEF_type (TD_abstract width Int ["test" "width"] @"{{.*}}format.sail":[[@LINE+1]]:0-[[@LINE+1]]:36))
type width : Int = config test.width
// CHECK: (DEF_constraint (in (id width) [32 64]))
constraint width in {32, 64}

// CHECK: (DEF_register (app bitvector [(nexp (id width))]) R _
register R : bitvector(width)

val choose : bitvector(8) -> bitvector(8)
// A match whose last arm is a match is serialized as a chain and read back
// as nested matches.
// CHECK: (DEF_fundef (FD_function nonrec _ [(FCL_funcl {@"{{.*}}format.sail":[[@LINE+3]]:9-{{.*}}} choose
// CHECK-SAME: (E_match (E_id x {{.*}}) [(Pat_exp (P_lit (L_hex "00") {{.*}}) (E_lit (L_hex "01") {{.*}}) {{.*}}) (Pat_exp (P_wild {{.*}}) (E_match (E_id x
// CHECK-SAME: :(app bitvector [(nexp 8)]) $[("complete" _)])
function choose(x) =
  match x {
    0x00 => 0x01,
    _ => match x { 0xFF => 0x02, _ => x },
  }

val deep : bitvector(8) -> bitvector(8)
// A chain with links is read back as matches nested in order.
// CHECK: deep (Pat_exp (P_id x {{.*}} (E_match {{.*}} (L_hex "00") {{.*}} (E_match {{.*}} (L_hex "01") {{.*}} (E_match {{.*}} (L_hex "02") {{.*}} (E_match {{.*}} (L_hex "03")
function deep(x) =
  match x {
    0x00 => 0x01,
    _ => match x {
      0x01 => 0x02,
      _ => match x { 0x02 => 0x03, _ => match x { 0x03 => 0x04, _ => x } },
    },
  }

val enabled : unit -> bool
// CHECK: (E_config ["test" "enabled"] @"{{.*}}format.sail":[[@LINE+1]]:21-[[@LINE+1]]:40 :bool)
function enabled() = config test.enabled : bool

// Literals of width zero, integers beyond 63 bits, reals, and escapes in
// strings.
// CHECK: (E_lit (L_hex "") {{.*}}:(app bitvector [(nexp 0)]))
let empty : bitvector(0) = 0x_
// CHECK: (E_lit (L_num 123456789012345678901234567890) {{.*}}:(app atom [(nexp 123456789012345678901234567890)]))
let big : int = 123456789012345678901234567890
// CHECK: (E_lit (L_real 13 4) {{.*}}:real)
let ratio : real = 3.25
// CHECK: (E_lit (L_string "a\"b\\c\nd\te\x01\xe9") {{.*}}:string)
let text : string = "a\"b\\c\nd\te\x01\xe9"

/*! A documented union. */
// CHECK: {@"{{.*}}format.sail":[[@LINE+1]]:0-{{.*}} doc block " A documented union. "} (DEF_type (TD_variant shape [] [(Tu_ty_id {{.*}} int Circle) (Tu_ty_id {{.*}} unit Empty)] false
union shape = {
  Circle : int,
  Empty : unit,
}
