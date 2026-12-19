// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s 2>/dev/null
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/loops.yaml --check 300 \
// RUN:   -o %t.static.mlir
// RUN: FileCheck %s < %t.static.mlir
// RUN: not isakit-spec %t.mlir --config %S/Inputs/loops-dynamic.yaml 2>&1 \
// RUN:   | FileCheck %s --check-prefix=DYNAMIC
// REQUIRES: aslref

// The copies of a branch in a loop merge at the end of each iteration when a
// path from the branch returns, so the number of branches is linear in the
// number of iterations.
// CHECK-LABEL: func.func @returns(
// CHECK-COUNT-64: cf.cond_br
// CHECK-NOT: cf.cond_br
// CHECK: return

// The same holds when a path from the branch ends with an error.
// CHECK-LABEL: func.func @errors(
// CHECK-COUNT-128: cf.cond_br
// CHECK-NOT: cf.cond_br
// CHECK: return

// A copy that leaves an inner loop in the middle of an iteration merges with
// the others in the same iteration of the outer loop.
// CHECK-LABEL: func.func @nested(
// CHECK-COUNT-64: cf.cond_br
// CHECK-NOT: cf.cond_br
// CHECK: return

// A loop that a path may return from is split on an integer that decides its
// condition.
// CHECK-LABEL: func.func @search(
// CHECK: return

// DYNAMIC: specialization error: loop with a dynamic condition
var M : bits(32);
var D : bits(32);
var R : bits(8);

func AnyBoth(m : bits(32), d : bits(32)) => boolean
begin
  for e = 0 to 31 do
    if m[e] == '1' && d[e] == '1' then return TRUE; end;
  end;
  return FALSE;
end;

func instr_returns(instruction: bits(32))
begin
  R = if AnyBoth(M, D) then Ones{8} else Zeros{8};
end;

func instr_errors(instruction: bits(32))
begin
  var r : bits(32) = Zeros{32};
  for e = 0 to 31 do
    if M[e] == '1' then
      case instruction[1:0] of
        when '00' => r[e] = D[e];
        when '01' => r[e] = NOT D[e];
        when '10' => r[e] = '1';
      end;
    end;
  end;
  D = r;
end;

func Scan(m : bits(32), d : bits(32)) => integer
begin
  for i = 0 to 3 do
    var j : integer = 0;
    while j < 8 && m[i * 8 + j] == '1' do
      if d[i * 8 + j] == '1' then return i; end;
      j = j + 1;
    end;
  end;
  return 4;
end;

func instr_nested(instruction: bits(32))
begin
  R = Scan(M, D)[7:0];
end;

func Search(a : integer, x : bits(8)) => integer
begin
  var b : integer = 0;
  while x != '00000000' && 3 * b < a do
    if x == '00000001' then return 0; end;
    b = b + 1;
  end;
  return b;
end;

func instr_search(instruction: bits(32))
begin
  R = Search(UInt(instruction[7:0]), M[7:0])[7:0];
end;

func instr_dynamic(instruction: bits(32))
begin
  var x = M;
  while !IsZero(x) && !IsZero(x XOR D) do
    if x == 5[31:0] then return; end;
    x = x AND (x - 1);
  end;
  M = x;
end;

func main() => integer
begin
  return 0;
end;
