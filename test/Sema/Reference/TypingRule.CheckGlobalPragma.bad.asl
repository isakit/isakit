// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
// Illegal: x is undefined and (2==3.0) does not match any operation.
pragma bad_pragma 1, (2==3.0), x;
