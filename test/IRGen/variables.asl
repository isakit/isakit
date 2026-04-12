// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

// Let binding
func LetBinding(a: integer) => integer
begin
  let x = a;
  return x;
end;

// Var declaration with init
func VarWithInit(a: integer) => integer
begin
  var x: integer = a;
  return x;
end;

// Var without init (base value)
func VarNoInit() => integer
begin
  var x: integer;
  return x;
end;

// Var assignment
func VarAssign(a: integer, b: integer) => integer
begin
  var x: integer = a;
  x = b;
  return x;
end;

// Bitvector var with zero init
func BvVar() => bits(8)
begin
  var x: bits(8);
  return x;
end;

// Boolean var
func BoolVar() => boolean
begin
  var f: boolean;
  return f;
end;

// Functions appear in reverse order in output.
// CHECK-LABEL: func.func private @BoolVar
// CHECK: arith.constant false
// CHECK: var.local "f" = %{{.*}} : !var.ref<i1>

// CHECK-LABEL: func.func private @BvVar
// CHECK: arith.constant 0 : i8
// CHECK: var.local "x" = %{{.*}} : !var.ref<i8>

// CHECK-LABEL: func.func private @VarAssign
// CHECK: var.local "x"
// CHECK: var.local.write
// CHECK: var.local.read

// CHECK-LABEL: func.func private @VarNoInit
// CHECK: %[[ZERO:.*]] = ap.constant 0
// CHECK: var.local "x" = %[[ZERO]] : !var.ref<!ap.int>

// CHECK-LABEL: func.func private @VarWithInit
// CHECK-SAME: (%[[A:.*]]: !ap.int)
// CHECK: %[[REF:.*]] = var.local "x" = %[[A]] : !var.ref<!ap.int>
// CHECK: %[[V:.*]] = var.local.read %[[REF]]
// CHECK: return %[[V]] : !ap.int

// CHECK-LABEL: func.func private @LetBinding
// CHECK-SAME: (%[[A:.*]]: !ap.int)
// CHECK: return %[[A]] : !ap.int
