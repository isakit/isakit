// RUN: %aslkit --emit-aslir -Wa,--no-stdlib %s | FileCheck %s

// Simple for loop that accumulates a sum.
// CHECK-LABEL: func.func private @SumTo
// CHECK-NOT: asl.local
// CHECK:   cf.br ^[[HEADER:.*]](
// CHECK: ^[[HEADER]](%{{.*}}: !asl.int, %{{.*}}: !asl.int):
// CHECK:   asl.le_int
// CHECK:   cf.cond_br
// CHECK:   asl.add_int
// CHECK:   cf.br ^[[HEADER]]
// CHECK:   return
func SumTo(n : integer) => integer
begin
  var sum : integer = 0;
  for i = 0 to n do
    sum = sum + i;
  end;
  return sum;
end;

// Downward for loop.
// CHECK-LABEL: func.func private @CountDown
// CHECK-NOT: asl.local
// CHECK:   asl.ge_int
// CHECK:   cf.cond_br
// CHECK:   asl.sub_int
// CHECK:   cf.br
func CountDown(n : integer) => integer
begin
  var count : integer = 0;
  for i = n downto 0 do
    count = count + 1;
  end;
  return count;
end;
