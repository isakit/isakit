// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

func ArrayGet(a: array[[4]] of integer, i: integer{0..3}) => integer
begin
  return a[[i]];
end;

func ArraySet(a: array[[4]] of integer, i: integer{0..3}, v: integer) => array[[4]] of integer
begin
  var r = a;
  r[[i]] = v;
  return r;
end;

type Dir of enumeration { Dir_N, Dir_S, Dir_E, Dir_W };

func EnumArray(a: array[[Dir]] of integer, d: Dir) => integer
begin
  return a[[d]];
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @EnumArray
// CHECK: hw.array_get

// CHECK-LABEL: func.func private @ArraySet
// CHECK: var.local.read
// CHECK: hw.array_inject
// CHECK: var.local.write

// CHECK-LABEL: func.func private @ArrayGet
// CHECK: hw.array_get
