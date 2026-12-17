var R : array[[4]] of bits(8);

func instr_chain(instruction: bits(32))
begin
  var r : bits(8);
  if instruction[0] == '1' then
    r = R[[1]];
  else
    r = R[[2]];
  end;
  let n = UInt(r[2:0]);
  R[[3]] = ZeroExtend{8}(r[n:0]);
  R[[0]] = r;
end;

func main() => integer
begin
  return 0;
end;
