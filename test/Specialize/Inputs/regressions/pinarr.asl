var R : array [[4]] of bits(8);
var X : bits(8);

func instr_p(instruction: bits(32))
begin
  let n = UInt(instruction[1:0]);
  X = R[[n]];
end;

func main() => integer
begin
  return 0;
end;
