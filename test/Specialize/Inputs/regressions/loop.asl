var R : array[[4]] of bits(8);

func instr_loop(instruction: bits(32))
begin
  var x : integer = UInt(instruction[3:0]);
  var prev : integer = 0;
  repeat
    prev = x;
    x = x + 1;
  until prev >= 3 looplimit 20;
  R[[0]] = x[7:0];
end;

func main() => integer
begin
  return 0;
end;
