var R : bits(8);

func Get() => bits(8)
begin
  return Zeros{8};
end;

func instr_negsplit(instruction: bits(32))
begin
  let k = SInt(Get());
  if k >= -2 then
    if k <= 1 then
      let y = ARBITRARY : integer{k..k};
      R = y[7:0];
    end;
  end;
end;

func main() => integer
begin
  return 0;
end;
