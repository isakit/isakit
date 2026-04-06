// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
type SuperEnum of enumeration {LOW, HIGH};

// Illegal: enumeration {TOP, BOTTOM} does not subtype-satisfy SuperEnum of structure
// enumeration {LOW, HIGH}
type SubEnumIllegal2 of enumeration {TOP, BOTTOM} subtypes SuperEnum;
