// RUN: %aslc --type-check-only %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
type superInt   of integer;
type subInt     of integer subtypes superInt;
type subsubInt  of integer subtypes subInt;
type otherInt   of integer;
