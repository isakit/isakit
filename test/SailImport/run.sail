// RUN: %sail --memo-z3-path %t.z3 --isakit -o %t.msgpack %s
// RUN: isakit --spec %t.msgpack --run
// REQUIRES: sail

// A main function that takes unit runs and exits with status zero.

default Order dec

$include <prelude.sail>

register R : bits(8)

val main : unit -> unit
function main() = R = 0x01
