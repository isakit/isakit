var R : array [[4]] of bits(8);

func instr_wh(instruction: bits(32))
begin
  let first = R[[2]];
  R[[3]] = first;
  let n = UInt(instruction[1:0]);
  let d = UInt(instruction[3:2]);
  R[[d]] = R[[n]] + first;
end;

func main() => integer
begin
  return 0;
end;
