// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

type Flags of record { n: bits(1), z: bits(1), c: bits(1), v: bits(1) };

func SetField(f: Flags) => Flags
begin
  var r = f;
  r.n = '1';
  return r;
end;

func ChainAssign(f: Flags, b: bits(1)) => Flags
begin
  var r = f;
  r.n = b;
  r.z = b;
  return r;
end;

func ArrayAssign(a: array[[4]] of integer, v: integer) => array[[4]] of integer
begin
  var r = a;
  r[[0]] = v;
  return r;
end;

func Discard(x: integer) => integer
begin
  - = x;
  return 0;
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @Discard
// CHECK-NOT: var.local.write

// CHECK-LABEL: func.func private @ArrayAssign
// CHECK: var.local.read
// CHECK: hw.array_inject
// CHECK: var.local.write

// CHECK-LABEL: func.func private @ChainAssign
// CHECK: var.local.read
// CHECK: hw.struct_inject
// CHECK: var.local.write

// CHECK-LABEL: func.func private @SetField
// CHECK: var.local.read
// CHECK: hw.struct_inject %{{.*}}["n"]
// CHECK: var.local.write
