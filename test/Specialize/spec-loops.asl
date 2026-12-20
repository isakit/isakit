// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s 2>/dev/null
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/loops.yaml --check 300 \
// RUN:   -o %t.static.mlir
// RUN: FileCheck %s < %t.static.mlir
// RUN: not isakit-spec %t.mlir --config %S/Inputs/loops-dynamic.yaml \
// RUN:   --only dynamic 2>&1 | FileCheck %s --check-prefix=DYNAMIC
// RUN: not isakit-spec %t.mlir --config %S/Inputs/loops-dynamic.yaml \
// RUN:   --only forever 2>&1 | FileCheck %s --check-prefix=DYNAMIC
// RUN: not isakit-spec %t.mlir --config %S/Inputs/loops-dynamic.yaml \
// RUN:   --only both 2>&1 | FileCheck %s --check-prefix=DYNAMIC
// REQUIRES: aslref

// The copies of a branch in a loop merge in the same iteration when a path
// from the branch returns, so the number of branches is linear in the number of
// iterations.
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

// The copies merge before the next statement of the iteration, so the number
// of branches is also linear in the number of statements.
// CHECK-LABEL: func.func @statements(
// CHECK-COUNT-32: cf.cond_br
// CHECK-NOT: cf.cond_br
// CHECK: return

// The same holds in a loop whose condition follows its body.
// CHECK-LABEL: func.func @repeats(
// CHECK-COUNT-94: cf.cond_br
// CHECK-NOT: cf.cond_br
// CHECK: return

// An exception that leaves two loops at once continues in the loop around
// them, whose counter stays static.
// CHECK-LABEL: func.func @throws(
// CHECK-COUNT-16: cf.cond_br
// CHECK-NOT: cf.cond_br
// CHECK: return

// The copies of a branch on a conjunction merge within the copies of an
// enclosing branch that a path may return from.
// CHECK-LABEL: func.func @conjunctions(
// CHECK-COUNT-36: cf.cond_br
// CHECK-NOT: cf.cond_br
// CHECK: return

// CHECK-LABEL: func.func @inner(
// CHECK-COUNT-66: cf.cond_br
// CHECK-NOT: cf.cond_br
// CHECK: return

// A loop with a static number of iterations is not split on an integer that a
// branch in it depends on, whether its test comes before or after its body.
// CHECK-LABEL: func.func @counted(
// CHECK-COUNT-64: cf.cond_br
// CHECK-NOT: cf.cond_br
// CHECK: return
// CHECK-LABEL: func.func @countedrepeat(
// CHECK-COUNT-64: cf.cond_br
// CHECK-NOT: cf.cond_br
// CHECK: return

// A loop with a dynamic condition that a path may return from is split on an
// integer that decides the condition.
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

func instr_statements(instruction: bits(32))
begin
  var r : bits(32) = D;
  for i = 0 to 1 do
    if D[i] == '1' then if M[i] == '1' then return; end; r[i] = '0'; end;
    if D[2+i] == '1' then if M[2+i] == '1' then return; end; r[2+i] = '0'; end;
    if D[4+i] == '1' then if M[4+i] == '1' then return; end; r[4+i] = '0'; end;
    if D[6+i] == '1' then if M[6+i] == '1' then return; end; r[6+i] = '0'; end;
    if D[8+i] == '1' then if M[8+i] == '1' then return; end; r[8+i] = '0'; end;
    if D[10+i] == '1' then if M[10+i] == '1' then return; end; r[10+i] = '0'; end;
    if D[12+i] == '1' then if M[12+i] == '1' then return; end; r[12+i] = '0'; end;
    if D[14+i] == '1' then if M[14+i] == '1' then return; end; r[14+i] = '0'; end;
  end;
  D = r;
end;

func instr_repeats(instruction: bits(32))
begin
  var r : bits(32) = D;
  for i = 0 to 1 do
    var j : integer = 0;
    repeat
      let k = (i * 16 + j) as integer {0..31};
      if D[k] == '1' then
        if M[k] == '1' then return; end;
        r[k] = '0';
      end;
      j = j + 1;
    until j == 16 || M[(i * 16 + j) as integer {0..31}] == '0';
  end;
  D = r;
end;

type Leave of exception{-};

func instr_throws(instruction: bits(32))
begin
  var i : integer = 8;
  while i != 0 do
    try
      for j = 0 to 1 do
        for k = 0 to 1 do
          if M[j * 2 + k] == '1' then
            if D[j * 2 + k] == '1' then return; end;
            throw Leave{-};
          end;
        end;
      end;
      i = i - 4;
    catch
      when Leave => i = i - 4;
    end;
  end;
  R = Ones{8};
end;

func instr_conjunctions(instruction: bits(32))
begin
  var a : bits(8) = Zeros{8};
  for i = 0 to 1 do
    if M[30+i] == '1' then
      if D[30+i] == '1' then return; end;
      if M[0] == '1' && D[0] == '1' then a = a XOR 1[7:0]; end;
      if M[1] == '1' && D[1] == '1' then a = a XOR 2[7:0]; end;
      if M[2] == '1' && D[2] == '1' then a = a XOR 3[7:0]; end;
      if M[3] == '1' && D[3] == '1' then a = a XOR 4[7:0]; end;
      if M[4] == '1' && D[4] == '1' then a = a XOR 5[7:0]; end;
      if M[5] == '1' && D[5] == '1' then a = a XOR 6[7:0]; end;
      if M[6] == '1' && D[6] == '1' then a = a XOR 7[7:0]; end;
      if M[7] == '1' && D[7] == '1' then a = a XOR 8[7:0]; end;
    end;
  end;
  R = a;
end;

func Inner(m : bits(32), d : bits(32)) => integer
begin
  for i = 0 to 1 do
    if m[30+i] == '1' then
      for e = 0 to 15 do
        if m[e] == '1' && d[e] == '1' then return e; end;
      end;
    end;
  end;
  return 99;
end;

func instr_inner(instruction: bits(32))
begin
  R = Inner(M, D)[7:0];
end;

func Counted(n : integer, m : bits(32)) => integer
begin
  for i = 0 to 31 do
    if n > 1 then
      if m[i] == '1' then return i; end;
    end;
  end;
  return 99;
end;

func instr_counted(instruction: bits(32))
begin
  R = Counted(UInt(instruction[9:0]), M)[7:0];
end;

func CountedRepeat(n : integer, m : bits(32)) => integer
begin
  var i : integer = 0;
  repeat
    if n > 1 then
      if m[i] == '1' then return i; end;
    end;
    i = i + 1;
  until i == 32;
  return 99;
end;

func instr_countedrepeat(instruction: bits(32))
begin
  R = CountedRepeat(UInt(instruction[9:0]), M)[7:0];
end;

func Search(a : integer, x : bits(32)) => integer
begin
  var b : integer = 0;
  while (a + b) MOD 16 != 0 do
    if x[(b MOD 32) as integer {0..31}] == '1' then return 99; end;
    b = b + 1;
  end;
  return b;
end;

func instr_search(instruction: bits(32))
begin
  R = Search(UInt(instruction[4:0]), M)[7:0];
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

func instr_forever(instruction: bits(32))
begin
  var i : integer {0..31} = 0;
  while TRUE do
    if D[i] == '1' then
      if M[i] == '1' then return; end;
      R = R + 1;
    else
      R = R + 2;
    end;
    i = ((i + 1) MOD 32) as integer {0..31};
  end;
end;

func instr_both(instruction: bits(32))
begin
  var i : integer {0..31} = 0;
  while TRUE do
    if D[i] == '1' && M[i] == '1' then return; end;
    i = ((i + 1) MOD 32) as integer {0..31};
  end;
end;

func main() => integer
begin
  return 0;
end;
