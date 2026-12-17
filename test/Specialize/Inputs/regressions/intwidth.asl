var N : integer{0..7};
var R : bits(8);

func instr_a(instruction: bits(32))
begin
  if N < 7 then
    N = (N + 1) as integer{0..7};
  end;
  R = instruction[7:0];
end;

func instr_b(instruction: bits(32))
begin
  N = 0;
end;

func main() => integer
begin
  return 0;
end;
