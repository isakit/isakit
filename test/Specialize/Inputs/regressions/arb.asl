var R : array[[4]] of bits(8);

func instr_arb(instruction: bits(32))
begin
  let x : bits(8) = ARBITRARY : bits(8);
  if instruction[0] == '1' then
    R[[0]] = x;
  end;
  let k : integer{0..3} = ARBITRARY : integer{0..3};
  R[[k]] = instruction[7:0];
end;

func main() => integer
begin
  return 0;
end;
