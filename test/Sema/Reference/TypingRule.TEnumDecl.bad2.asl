// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
type SuperEnum of enumeration {LOW, HIGH};

// Illegal: no enumeration literal may appear in multiple enumeration type declarations.
type SubEnumIllegal1 of enumeration {LOW, HIGH} subtypes SuperEnum;
