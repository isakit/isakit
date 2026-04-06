// RUN: %not %aslkit --sema %s 2>&1 | FileCheck %s
// CHECK: ASL Type error
type MyException of exception{-};
// Illegal: only singular types can be used for config storage elements.
config d: MyException = MyException{-};
