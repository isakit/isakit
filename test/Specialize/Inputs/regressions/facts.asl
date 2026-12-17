var R : bits(32);

func instr_fa(instruction: bits(32))
begin
  let n = UInt(instruction[5:0]);
  let m = n + 1;
  assert m <= 32;
  R = ZeroExtend{32}(instruction[n:0]);
end;

func main() => integer
begin
  return 0;
end;
