// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s 2>/dev/null
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/control.yaml --check 300 \
// RUN:   -o %t.static.mlir
// RUN: FileCheck %s < %t.static.mlir
// REQUIRES: aslref

// The copies of a branch on a condition that a short-circuit operator
// passes through a block argument merge again where they meet, so each
// conjunction adds two branches to the residual code.
// CHECK-LABEL: func.func @ands(
// CHECK-COUNT-8: cf.cond_br
// CHECK-NOT: cf.cond_br
// CHECK: return
// A loop whose condition computes its operand again in each iteration is
// split on the operand. Each run of a loop in a function called twice, and
// a loop within another loop, split on their operands too.
// CHECK-LABEL: func.func @search(
// CHECK: return
// CHECK-LABEL: func.func @twice(
// CHECK: return
// CHECK-LABEL: func.func @nested(
// CHECK: return
var X : bits(32);
var Log : bits(8);
var Log2 : bits(8);

func instr_ands(instruction: bits(32))
begin
  var acc : bits(32) = X;
  if instruction[0] == '1' && instruction[1] == '1' then acc = acc + 1; end;
  if instruction[2] == '1' && instruction[3] == '1' then acc = acc + 2; end;
  if instruction[4] == '1' && instruction[5] == '1' then acc = acc + 3; end;
  if instruction[6] == '1' && instruction[7] == '1' then acc = acc + 4; end;
  X = acc;
end;

func instr_search(instruction: bits(32))
begin
  let a = UInt(instruction[7:0]);
  var b : integer = 0;
  while b * b < a + 3 do
    b = b + 1;
  end;
  Log = b[7:0];
end;

func Count(a : integer) => integer
begin
  var b : integer = 0;
  while 3 * b < a do
    b = b + 1;
  end;
  return b;
end;

func instr_twice(instruction: bits(32))
begin
  Log = Count(UInt(instruction[9:0]))[7:0];
  Log2 = Count(UInt(instruction[19:10]))[7:0];
end;

func instr_nested(instruction: bits(32))
begin
  var s : integer = 0;
  for i = 0 to 0 do
    let a = UInt(instruction[i*10+9:i*10]);
    var b : integer = 0;
    while 3 * b < a do
      b = b + 1;
    end;
    s = s + b;
  end;
  Log = s[7:0];
end;

func main() => integer
begin
  return 0;
end;
