// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
type SuperRec of record{-};
type SubRec subtypes SuperRec;
func structured_procedure(r: SuperRec) begin pass; end;
// Illegal as `SubRec` subtype-satisfies `SuperRec`.
func structured_procedure(r: SubRec) begin pass; end;
