var R : array[[4]] of bits(8);

func instr_origin(instruction: bits(32))
begin
  let x = UInt(instruction[3:0]);
  var y : integer;
  if x == 5 then
    y = x;
  else
    y = 5;
  end;
  var z : integer;
  if instruction[4] == '1' then
    z = y;
  else
    z = x;
  end;
  R[[0]] = z[7:0];
end;

func main() => integer
begin
  return 0;
end;
