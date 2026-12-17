type Mode of enumeration { Off, On, Auto };
var M : Mode;
var L : Mode;
var R : bits(8);

func instr_mode(instruction: bits(32))
begin
  let k = instruction[1:0];
  L = M;
  if M == On then
    M = Auto;
  elsif k == '11' then
    M = ARBITRARY : Mode;
  end;
  if M == Auto then
    R = instruction[9:2];
  end;
end;

func main() => integer
begin
  return 0;
end;
