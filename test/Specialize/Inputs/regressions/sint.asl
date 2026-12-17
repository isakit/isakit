var X : integer{-8..7};

func Note(v: integer{-1..0})
begin
  pass;
end;

func instr_si(instruction: bits(32))
begin
  let v = SInt(instruction[0:0]);
  Note(v);
  X = v;
end;

func instr_sj(instruction: bits(32))
begin
  X = SInt(instruction[3:0]);
end;

func main() => integer
begin
  return 0;
end;
