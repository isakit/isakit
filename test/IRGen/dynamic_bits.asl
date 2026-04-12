// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

func DynReturn{N}(x: bits(N)) => bits(N)
begin
  return x;
end;

func DynAdd{N}(a: bits(N), b: bits(N)) => bits(N)
begin
  return a + b;
end;

func DynNot{N}(x: bits(N)) => bits(N)
begin
  return NOT x;
end;

func DynSlice{N}(x: bits(N), i: integer) => bits(1)
begin
  return x[i +: 1];
end;

func CallDyn(x: bits(8)) => bits(8)
begin
  return DynReturn{8}(x);
end;

func DynCond(b: boolean) => bits(4)
begin
  let n: integer{4, 8} = if b then 4 else 8;
  var x: bits(n);
  return x[0 +: 4];
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @DynCond
// CHECK: scf.if

// CHECK-LABEL: func.func private @DynReturn
// CHECK-SAME: (%[[N:.*]]: !ap.int, %[[X:.*]]: !dyn.bits) -> !dyn.bits
// CHECK: return %[[X]]

// CHECK-LABEL: func.func private @CallDyn
// CHECK: dyn.from_static %{{.*}} : i8 -> !dyn.bits
// CHECK: call @DynReturn

// CHECK-LABEL: func.func private @DynSlice
// CHECK: dyn.extract

// CHECK-LABEL: func.func private @DynNot
// CHECK: dyn.not

// CHECK-LABEL: func.func private @DynAdd
// CHECK: dyn.add
