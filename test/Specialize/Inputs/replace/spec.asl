var R : bits(8);

func Plain(x : bits(8)) => bits(8)
begin
  return x;
end;

func Inverted(x : bits(8)) => bits(8)
begin
  return NOT x;
end;

func Count(x : integer) => bits(8)
begin
  return x[7:0];
end;

func Execute(instr : bits(32))
begin
  R = Plain(instr[7:0]);
end;

func Wrapped(x : bits(8)) => bits(8)
begin
  return NOT Plain(x);
end;

func Sized{N}(x : bits(N)) => bits(N)
begin
  return x;
end;

func Pair(n : integer, x : bits(8)) => bits(8)
begin
  return x;
end;
