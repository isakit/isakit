// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// Simple if with early return -- uses cf.cond_br, return terminates the block.
// CHECK-LABEL: func.func private @EarlyReturn
// CHECK:   cf.cond_br
// CHECK:     return
func EarlyReturn(c : boolean, x : bits(32)) => bits(32)
begin
  if c then
    return x;
  end;
  return x;
end;

// If that mutates a variable -- mem2reg promotes to block arguments.
// CHECK-LABEL: func.func private @MutateVar
// CHECK-NOT: asl.local
// CHECK:   cf.cond_br
// CHECK:   cf.br ^{{.*}}(%arg2
// CHECK:   return
func MutateVar(c : boolean, a : bits(32), b : bits(32)) => bits(32)
begin
  var x : bits(32) = a;
  if c then
    x = b;
  end;
  return x;
end;

// If/else with explicit else branch, both sides mutate.
// CHECK-LABEL: func.func private @BothMutate
// CHECK-NOT: asl.local
// CHECK:   cf.cond_br
// CHECK:   cf.br ^{{.*}}(%arg1
// CHECK:   cf.br ^{{.*}}(%arg2
// CHECK:   return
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

// Nested if -- inner if mutates via block arguments after mem2reg.
// CHECK-LABEL: func.func private @NestedIf
// CHECK-NOT: asl.local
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
// CHECK-LABEL: func.func private @NoMutation
// CHECK-NOT: asl.local
// CHECK:   cf.cond_br
// CHECK:   return
func NoMutation(c : boolean, x : bits(32)) => bits(32)
begin
  if c then
    return x;
  end;
  return x;
end;

// Conditional expression uses structured scf.if with yields.
// CHECK-LABEL: func.func private @CondExpr
// CHECK:   scf.if %{{.*}} -> (!asl.int)
// CHECK:     scf.yield %arg0
// CHECK:   } else {
// CHECK:     scf.yield %arg1
func CondExpr(x : integer, y : integer) => integer
begin
  return if x > y then x else y;
end;
