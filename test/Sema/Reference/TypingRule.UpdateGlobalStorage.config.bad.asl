// RUN: %not %aslkit --sema %S/../../../isa/stdlib.asl %s 2>&1 | FileCheck %s
// CHECK: type error
// XFAIL: *
type MyException of exception{-};
// Illegal: only singular types can be used for config storage elements.
config d: MyException = MyException{-};
