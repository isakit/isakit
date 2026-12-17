var R : array[[4]] of bits(2);

func instr_extui(instruction: bits(32))
begin
  if instruction[0] == '1' then
    R[[0]] = '01';
  else
    R[[0]] = '00';
  end;
end;

func main() => integer
begin
  return 0;
end;
