// RUN: %aslref --no-exec --serialize-bin %t.msgpack %s
// RUN: isakit-import %t.msgpack -o %t.mlir
// RUN: isakit-spec %t.mlir --config %S/Inputs/split-facts.yaml --check 300 \
// RUN:   | FileCheck %s
// REQUIRES: aslref

// The width of the expanded immediate is a split on a value that the width
// of the element decides, while the width of the element is still dynamic.
// A copy whose values contradict the width that a fact gives the immediate
// once the width of the element is static never runs.
// CHECK-LABEL: func.func @expand(
// CHECK: isa.unreachable "infeasible path"
// CHECK: return
var R : bits(64);

func Expand{N}(imm8 : bits(8)) => bits(N)
begin
  assert N IN {16, 32, 64};
  let E : integer{} = (if N == 16 then 5 else (if N == 32 then 8 else 11));
  let F : integer{} = (N - E) - 1;
  let exp : bits(E) = NOT(imm8[6]) :: Replicate{E - 3}(imm8[6]) :: imm8[5:4];
  let frac : bits(F) = imm8[3:0] :: Zeros{F - 4};
  return imm8[7] :: exp :: frac;
end;

func instr_expand(instruction : bits(32))
begin
  let size = instruction[9:8];
  if size == '00' then return; end;
  let esize : integer{} = 8 << UInt(size);
  let imm : bits(esize) = Expand{esize}(instruction[7:0]);
  var result : bits(64) = R;
  for e = 0 to (64 DIV esize) - 1 do
    if instruction[10 + e] == '1' then
      result[e * esize +: esize] = imm;
    end;
  end;
  R = result;
end;

func main() => integer
begin
  return 0;
end;
