// RUN: %aslc --emit-mlir -Wa,--no-stdlib %s | %sl-opt | FileCheck %s

func IfElse(b: boolean, x: integer) => integer
begin
  var r: integer = 0;
  if b then
    r = x;
  else
    r = x + 1;
  end;
  return r;
end;

func CondExpr(b: boolean, x: integer, y: integer) => integer
begin
  return if b then x else y;
end;

func ForUp(n: integer) => integer
begin
  var s: integer = 0;
  for i = 1 to n do
    s = s + i;
  end;
  return s;
end;

func WhileLoop(n: integer) => integer
begin
  var i: integer = 0;
  while i < n looplimit 1000 do
    i = i + 1;
  end;
  return i;
end;

func RepeatUntil(n: integer) => integer
begin
  var i: integer = 0;
  repeat
    i = i + 1;
  until i >= n looplimit 1000;
  return i;
end;

func EarlyReturn(b: boolean, x: integer) => integer
begin
  if b then
    return x;
  end;
  return 0;
end;

// Functions appear in reverse order in the output.

// CHECK-LABEL: func.func private @EarlyReturn
// CHECK: cf.cond_br
// CHECK: return

// CHECK-LABEL: func.func private @RepeatUntil
// CHECK: cf.br ^[[BODY:.*]]
// CHECK: ^[[BODY]]:
// CHECK: cf.cond_br %{{.*}}, ^[[EXIT:.*]], ^[[BODY]]
// CHECK: ^[[EXIT]]:

// CHECK-LABEL: func.func private @WhileLoop
// CHECK: cf.br ^[[HEADER:.*]]
// CHECK: ^[[HEADER]]:
// CHECK: ap.cmpi lt
// CHECK: cf.cond_br %{{.*}}, ^[[BODY:.*]], ^[[EXIT:.*]]
// CHECK: ^[[BODY]]:
// CHECK: cf.br ^[[HEADER]]
// CHECK: ^[[EXIT]]:

// CHECK-LABEL: func.func private @ForUp
// CHECK: cf.br ^[[HEADER:.*]](%{{.*}} : !ap.int)
// CHECK: ^[[HEADER]](%[[I:.*]]: !ap.int):
// CHECK: ap.cmpi gt, %[[I]], %{{.*}}
// CHECK: cf.cond_br %{{.*}}, ^[[EXIT:.*]], ^[[BODY:.*]]
// CHECK: ^[[BODY]]:
// CHECK: ap.addi %{{.*}}, %[[I]]
// CHECK: cf.br ^[[HEADER]]
// CHECK: ^[[EXIT]]:

// CHECK-LABEL: func.func private @CondExpr
// CHECK: scf.if %{{.*}} -> (!ap.int)
// CHECK:   scf.yield
// CHECK: } else {
// CHECK:   scf.yield

// CHECK-LABEL: func.func private @IfElse
// CHECK: cf.cond_br %{{.*}}, ^[[THEN:.*]], ^[[ELSE:.*]]
// CHECK: ^[[THEN]]:
// CHECK: cf.br ^[[MERGE:.*]]
// CHECK: ^[[ELSE]]:
// CHECK: cf.br ^[[MERGE]]
// CHECK: ^[[MERGE]]:
