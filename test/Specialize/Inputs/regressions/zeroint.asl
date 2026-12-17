var R : bits(8);
var Q : bits(8);

func instr_zeroint(instruction: bits(32))
begin
  let x : integer = ARBITRARY : integer;
  R = x[7:0];
  Q = x[7:0];
end;

func main() => integer
begin
  return 0;
end;
