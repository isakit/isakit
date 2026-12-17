type Desc of record { size: integer, ok: boolean };
var R : bits(8);

func Fresh() => Desc
begin
  var d : Desc = ARBITRARY : Desc;
  d.ok = TRUE;
  return d;
end;

func instr_ai(instruction: bits(32))
begin
  let d = Fresh();
  if d.ok then
    R = instruction[7:0];
  end;
end;

func main() => integer
begin
  return 0;
end;
