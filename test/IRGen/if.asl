// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// Simple if with early return -- uses cf.cond_br, return terminates the block.
// CHECK-LABEL: asl.func @EarlyReturn
// CHECK:   cf.cond_br
// CHECK:     asl.return
func EarlyReturn(c : boolean, x : bits(32)) => bits(32)
begin
  if c then
    return x;
  end;
  return x;
end;

// If/else that mutates a variable -- uses local read/write.
// CHECK-LABEL: asl.func @MutateVar
// CHECK:   asl.local : !asl.ref
// CHECK:   asl.local.write
// CHECK:   cf.cond_br
// CHECK:   asl.local.write
// CHECK:   asl.local.read
// CHECK:   asl.return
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
// CHECK:   asl.local : !asl.ref
// CHECK:   cf.cond_br
// CHECK:   asl.local.write
// CHECK:   asl.local.write
// CHECK:   asl.local.read
// CHECK:   asl.return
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

// Nested if -- inner if mutates via local write.
// CHECK-LABEL: asl.func @NestedIf
// CHECK:   asl.local : !asl.ref
// CHECK:   cf.cond_br
// CHECK:     cf.cond_br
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

// If with no mutation -- no locals, just branches.
// CHECK-LABEL: asl.func @NoMutation
// CHECK-NOT: asl.local
// CHECK:   cf.cond_br
// CHECK:   asl.return
func NoMutation(c : boolean, x : bits(32)) => bits(32)
begin
  if c then
    return x;
  end;
  return x;
end;

// Conditional expression -- still uses structured asl.if with yields.
// CHECK-LABEL: asl.func @CondExpr
// CHECK:   asl.if %{{.*}} -> (!asl.int)
// CHECK:     asl.yield %arg0
// CHECK:   } else {
// CHECK:     asl.yield %arg1
func CondExpr(x : integer, y : integer) => integer
begin
  return if x > y then x else y;
end;
