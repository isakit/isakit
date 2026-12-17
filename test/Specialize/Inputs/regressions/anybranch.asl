type Desc of record { size: integer, ok: boolean };
var R : bits(8);

func instr_ab(instruction: bits(32))
begin
  let d : Desc = ARBITRARY : Desc;
  if d.size > 3 then
    R = instruction[7:0];
  end;
end;

func main() => integer
begin
  return 0;
end;
