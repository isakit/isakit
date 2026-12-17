// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack | FileCheck %s
// REQUIRES: aslref

// An else-if chain is a chain of conditional branches.
// CHECK-LABEL: func.func @Branches
// CHECK: cf.cond_br %{{.*}}, ^[[A:.*]], ^[[B:.*]]
// CHECK: ^[[A]]:
// CHECK: return
// CHECK: ^[[B]]:
// CHECK: cf.cond_br
func Branches(n: integer) => integer
begin
  if n < 0 then
    return 0;
  elsif n == 0 then
    return 1;
  else
    return 2;
  end;
end;

// Loop indices and mutable locals live in var locals until mem2reg.
// CHECK-LABEL: func.func @Loops
// CHECK: %[[TOTAL:.*]] = var.local : !var.ref<!ap.int>
// CHECK: %[[I:.*]] = var.local : !var.ref<!ap.int>
// CHECK: cf.br ^[[HEAD:.*]]
// CHECK: ^[[HEAD]]:
// CHECK: %[[IV:.*]] = var.load %[[I]]
// CHECK: ap.int.cmp le, %[[IV]], %arg0
// CHECK: ap.int.add %[[IV]]
// CHECK: cf.br ^[[HEAD]]
// CHECK: ap.int.cmp ge
// CHECK: ap.int.constant -1
// A loop with a limit counts its iterations.
// CHECK: %[[LIMIT:.*]] = ap.int.constant 100
// CHECK: isa.assert %{{.*}}, "loop limit exceeded"
// CHECK: ap.int.cmp lt
func Loops(n: integer) => integer
begin
  var total: integer = 0;
  for i = 0 to n do
    total = total + i;
  end;
  for j = n downto 0 do
    total = total - j;
  end;
  while total < 10 looplimit 100 do
    total = total + 1;
  end;
  repeat
    total = total - 1;
  until total < 5;
  return total;
end;

// CHECK-LABEL: func.func @Checks
// CHECK: isa.assert %{{.*}}, "assertion failed"
// CHECK: isa.print newline(%{{.*}}, %arg0 : !isa.string, !ap.int)
// CHECK: isa.unreachable "unreachable"
// CHECK: return
func Checks(n: integer)
begin
  assert n > 0;
  println "n", n;
  if n > 100 then
    unreachable;
  end;
end;
