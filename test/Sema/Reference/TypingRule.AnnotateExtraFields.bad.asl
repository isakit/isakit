// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error
type SubRecord subtypes Record with {-};
