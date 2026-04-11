// RUN: %aslc --type-check-only %s | FileCheck --allow-empty %s
// CHECK-NOT: type error
var a = 42;
let b = 42;
constant c = 42;
config d : integer = 42;
var e, f, g : integer;
