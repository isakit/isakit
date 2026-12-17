var N : integer{0..7};
var R : bits(8);

func instr_pinint(instruction: bits(32))
begin
  N = UInt(instruction[0]);
  R = instruction[7:0];
end;

func main() => integer
begin
  return 0;
end;
