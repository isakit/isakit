// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// While loop with a condition re-evaluated each iteration.
// CHECK-LABEL: func.func private @CountBits
// CHECK-NOT: asl.local
// CHECK:   cf.br ^[[HEADER:.*]](
// CHECK: ^[[HEADER]](%{{.*}}: !asl.int, %{{.*}}: !asl.int):
// CHECK:   asl.gt_int
// CHECK:   cf.cond_br {{.*}}, ^[[BODY:.*]], ^[[EXIT:.*]]
// CHECK: ^[[BODY]]:
// CHECK:   cf.br ^[[HEADER]]
// CHECK: ^[[EXIT]]:
// CHECK:   return
func CountBits(n : integer) => integer
begin
  var count : integer = 0;
  var x : integer = n;
  while x > 0 do
    count = count + 1;
    x = x DIV 2;
  end;
  return count;
end;
