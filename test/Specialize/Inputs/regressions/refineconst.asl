var R : bits(8);
var S : bits(256);

func instr_refineconst(instruction: bits(32))
begin
  let a = UInt(instruction[7:0]);
  let c = a < 64;
  if instruction[8] == '1' then
    R = instruction[7:0];
  end;
  if c then
    S = (2^a)[255:0];
  end;
end;

func main() => integer
begin
  return 0;
end;
