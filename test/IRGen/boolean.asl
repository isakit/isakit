// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

func BoolAnd(a: boolean, b: boolean) => boolean
begin return a && b; end;

func BoolOr(a: boolean, b: boolean) => boolean
begin return a || b; end;

func BoolNot(a: boolean) => boolean
begin return !a; end;

func BoolImpl(a: boolean, b: boolean) => boolean
begin return a ==> b; end;

func BoolEqv(a: boolean, b: boolean) => boolean
begin return a == b; end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @BoolEqv
// CHECK: arith.cmpi eq

// CHECK-LABEL: func.func private @BoolImpl
// CHECK: scf.if %{{.*}} -> (i1)
// CHECK:   scf.yield %{{.*}} : i1
// CHECK: } else {
// CHECK:   arith.constant true
// CHECK:   scf.yield

// CHECK-LABEL: func.func private @BoolNot
// CHECK: arith.constant true
// CHECK: arith.xori

// CHECK-LABEL: func.func private @BoolOr
// CHECK: scf.if %{{.*}} -> (i1)
// CHECK:   arith.constant true
// CHECK:   scf.yield
// CHECK: } else {
// CHECK:   scf.yield %{{.*}} : i1

// CHECK-LABEL: func.func private @BoolAnd
// CHECK: scf.if %{{.*}} -> (i1)
// CHECK:   scf.yield %{{.*}} : i1
// CHECK: } else {
// CHECK:   arith.constant false
// CHECK:   scf.yield
