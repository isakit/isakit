// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL {{.*}} error
// Illegal (parse error): 'config' storage must be initialized.
config uninitialized_config : integer;
