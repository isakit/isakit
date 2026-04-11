// RUN: %not %aslc --type-check-only %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error
type SubRecord subtypes Record with {-};
