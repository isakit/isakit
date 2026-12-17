var R : bits(8);
var S : bits(8);

func instr_dc(instruction: bits(32))
begin
  let a = UInt(instruction[3:0]);
  let c = a > 5;
  if instruction[4] == '1' then
    R = instruction[15:8];
  end;
  if c then
    S = instruction[15:8];
  end;
end;

func main() => integer
begin
  return 0;
end;
