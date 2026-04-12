// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

func PatSingle(x: integer) => boolean
begin
  return x IN {42};
end;

func PatRange(x: integer) => boolean
begin
  return x IN {0..10};
end;

func PatNot(x: integer) => boolean
begin
  return x IN !{5};
end;

func PatAny(x: integer) => boolean
begin
  return x IN {1, 2};
end;

func PatMask(x: bits(4)) => boolean
begin
  return x == '1xx0';
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @PatMask
// CHECK: comb.and
// CHECK: comb.icmp eq

// CHECK-LABEL: func.func private @PatAny
// CHECK: ap.cmpi eq
// CHECK: ap.cmpi eq
// CHECK: arith.ori

// CHECK-LABEL: func.func private @PatNot
// CHECK: ap.cmpi eq
// CHECK: arith.xori

// CHECK-LABEL: func.func private @PatRange
// CHECK: ap.cmpi ge
// CHECK: ap.cmpi le
// CHECK: arith.andi

// CHECK-LABEL: func.func private @PatSingle
// CHECK: ap.cmpi eq
