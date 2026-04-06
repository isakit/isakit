// RUN: %aslkit --sema %S/../../../isa/stdlib.asl %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
impdef          func Foo(bv : bits(2) { [0] lsb, [1] msb }) begin pass; end;
implementation  func Foo(bv : bits(2) { [0] lsb, [1] msb }) begin pass; end;
