// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

constant WIDTH = 32;

var counter: integer = 0;

var flags: bits(8) = '00000000';

let enabled: boolean = TRUE;

func ReadGlobal() => integer
begin
  return WIDTH;
end;

func WriteGlobal(v: integer)
begin
  counter = v;
end;

// Globals and functions in the output.
// CHECK: var.global @counter : !ap.int
// CHECK: var.global.write @counter
// CHECK: var.global @WIDTH : !ap.int
// CHECK: ap.constant 32
// CHECK: var.global @enabled : i1
// CHECK: var.global @flags : i8
