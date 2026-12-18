// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack 2>%t.err | FileCheck %s
// RUN: FileCheck %s --check-prefix=WARN < %t.err
// REQUIRES: aslref

config Depth : integer{1..8} = 8;
constant Fixed : integer{6} = 6;

// CHECK-LABEL: func.func @Literal(%arg0: !ap.int {isa.name = "n"}) -> !ap.int
// CHECK-SAME: attributes {isa.recurse_limit = #ap.int<4> : !ap.int}
func Literal(n: integer) => integer recurselimit 4
begin
  return if n <= 0 then 0 else Literal(n - 1);
end;

// CHECK-LABEL: func.func @Constant(%arg0: !ap.int {isa.name = "n"}) -> !ap.int
// CHECK-SAME: attributes {isa.recurse_limit = #ap.int<6> : !ap.int}
func Constant(n: integer) => integer recurselimit Fixed
begin
  return if n <= 0 then 0 else Constant(n - 1);
end;

// CHECK-LABEL: func.func @Global(%arg0: !ap.int {isa.name = "n"}) -> !ap.int
// CHECK-SAME: attributes {isa.recurse_limit = @Depth}
func Global(n: integer) => integer recurselimit Depth
begin
  return if n <= 0 then 0 else Global(n - 1);
end;

// WARN: warning: recursion limit of Expression is neither a literal nor a global and is ignored
// CHECK-LABEL: func.func @Expression(%arg0: !ap.int {isa.name = "n"}) -> !ap.int {
func Expression(n: integer) => integer recurselimit Depth + 1
begin
  return if n <= 0 then 0 else Expression(n - 1);
end;

// CHECK-LABEL: func.func @Choice() -> !ap.int
// CHECK-SAME: attributes {isa.override = "implementation"}
// CHECK: ap.int.constant 2
// CHECK-NOT: func.func @Choice
impdef func Choice() => integer
begin
  return 1;
end;

implementation func Choice() => integer
begin
  return 2;
end;

// CHECK-LABEL: func.func @Square(%arg0: !ap.int {isa.name = "x"}) -> !ap.int
// CHECK-SAME: attributes {isa.qualifier = "pure"}
pure func Square(x: integer) => integer
begin
  return x * x;
end;

// The standard library marks its subprograms as builtin.
// CHECK: func.func @Zeros(%arg0: !ap.int {isa.name = "N", isa.parameter}) -> !ap.bits
// CHECK-SAME: attributes {isa.builtin, isa.qualifier = "pure"}
