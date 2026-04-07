// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// Simple if with early return, no variable mutation.
// CHECK-LABEL: asl.func @EarlyReturn
// CHECK:   asl.if
// CHECK:     asl.return
func EarlyReturn(c : boolean, x : bits(32)) => bits(32)
begin
  if c then
    return x;
  end;
  return x;
end;

// If/else that mutates a variable -- should yield from both branches.
// CHECK-LABEL: asl.func @MutateVar
// CHECK:   asl.if %{{.*}} -> (!asl.bits<32>)
// CHECK:     asl.yield
// CHECK:   } else {
// CHECK:     asl.yield
func MutateVar(c : boolean, a : bits(32), b : bits(32)) => bits(32)
begin
  var x : bits(32) = a;
  if c then
    x = b;
  end;
  return x;
end;

// If/else with explicit else branch, both sides mutate.
// CHECK-LABEL: asl.func @BothMutate
// CHECK:   asl.if %{{.*}} -> (!asl.bits<32>)
// CHECK:     asl.yield
// CHECK:   } else {
// CHECK:     asl.yield
func BothMutate(c : boolean, a : bits(32), b : bits(32)) => bits(32)
begin
  var x : bits(32) = a;
  if c then
    x = a;
  else
    x = b;
  end;
  return x;
end;

// Nested if -- inner if mutates, outer should propagate.
// CHECK-LABEL: asl.func @NestedIf
// CHECK:   asl.if
// CHECK:     asl.if
func NestedIf(c1 : boolean, c2 : boolean, a : bits(32), b : bits(32)) => bits(32)
begin
  var x : bits(32) = a;
  if c1 then
    if c2 then
      x = b;
    end;
  end;
  return x;
end;

// If with no mutation -- no yields, no else needed.
// CHECK-LABEL: asl.func @NoMutation
// CHECK:   asl.if
// CHECK-NOT: else
// CHECK:   asl.return
func NoMutation(c : boolean, x : bits(32)) => bits(32)
begin
  if c then
    return x;
  end;
  return x;
end;

// Conditional expression -- both branches inside regions.
// CHECK-LABEL: asl.func @CondExpr
// CHECK:   asl.if %{{.*}} -> (!asl.int)
// CHECK:     asl.yield %arg0
// CHECK:   } else {
// CHECK:     asl.yield %arg1
func CondExpr(x : integer, y : integer) => integer
begin
  return if x > y then x else y;
end;
