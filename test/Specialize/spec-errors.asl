// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s 2>/dev/null
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: not isakit-spec %t.mlir --config %S/Inputs/loop.yaml 2>&1 \
// RUN:   | FileCheck %s --check-prefix=LOOP
// RUN: not isakit-spec %t.mlir --config %S/Inputs/bad-encoding.yaml 2>&1 \
// RUN:   | FileCheck %s --check-prefix=ENCODING
// RUN: isakit-spec %t.mlir --config %S/Inputs/loop-limit.yaml --check 100 \
// RUN:   | FileCheck %s --check-prefix=LIMIT
// REQUIRES: aslref

// A loop with a limit unrolls up to the limit, after which the path ends
// with the error of the limit.
// LIMIT: !isa.enum<"Outcome", ["Error_LE", "Retired"]>

// LOOP: specialization error: loop with a dynamic condition
// ENCODING: the encoding of short has 8 bits, but the window has 32
var R : array[[4]] of bits(8);

func instr_count(instruction: bits(32))
begin
  var x = instruction[7:0];
  var n : integer = 0;
  while !IsZero(x) do
    x = x AND (x - 1);
    n = n + 1;
  end;
  R[[0]] = n[7:0];
end;

func instr_count_limited(instruction: bits(32))
begin
  var x = instruction[7:0];
  var n : integer = 0;
  while !IsZero(x) looplimit 6 do
    x = x AND (x - 1);
    n = n + 1;
  end;
  R[[0]] = n[7:0];
end;

func main() => integer
begin
  return 0;
end;
