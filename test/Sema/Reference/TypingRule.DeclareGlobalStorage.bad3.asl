// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
// Illegal (parse error): 'config' storage must be initialized.
config uninitialized_config : integer;
