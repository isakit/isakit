// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

func Identity(a: integer) => integer
begin return a; end;

func NoOp()
begin
  pass;
end;

func ThreeArgs(a: integer, b: boolean, c: bits(8)) => integer
begin return a; end;

func CallIdentity(x: integer) => integer
begin return Identity(x); end;

func CallNoOp()
begin NoOp(); end;

func Width{N}(x: bits(N)) => integer
begin
  return N;
end;

func CallWidth(x: bits(8)) => integer
begin
  return Width{8}(x);
end;

func Factorial(n: integer) => integer recurselimit 100
begin
  if n <= 1 then
    return 1;
  end;
  return n * Factorial(n - 1);
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @Factorial
// CHECK: call @Factorial

// CHECK-LABEL: func.func private @Width
// CHECK-SAME: (%[[N:.*]]: !ap.int, %[[X:.*]]: !ap.bits) -> !ap.int

// CHECK-LABEL: func.func private @CallWidth
// CHECK: ap.constant 8 : !ap.int
// CHECK: ap.bits.from_static %{{.*}} : i8 -> !ap.bits
// CHECK: call @Width

// CHECK-LABEL: func.func private @NoOp
// CHECK-NOT: ->
// CHECK: return

// CHECK-LABEL: func.func private @CallNoOp
// CHECK: call @NoOp

// CHECK-LABEL: func.func private @Identity
// CHECK-SAME: (%[[A:.*]]: !ap.int) -> !ap.int
// CHECK: return %[[A]]

// CHECK-LABEL: func.func private @CallIdentity
// CHECK: call @Identity

// CHECK-LABEL: func.func private @ThreeArgs
// CHECK-SAME: (%{{.*}}: !ap.int, %{{.*}}: i1, %{{.*}}: i8)
