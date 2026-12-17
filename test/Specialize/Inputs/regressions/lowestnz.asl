var R : bits(8);

func instr_f(instruction: bits(32))
begin
  let s = LowestSetBitNZ(instruction[3:0]);
  R = ZeroExtend{8}(instruction[4:s+1]);
end;

func main() => integer
begin
  return 0;
end;
