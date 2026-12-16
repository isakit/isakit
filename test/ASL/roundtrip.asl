// RUN: %aslref --no-exec --serialize-typed --serialize-bin %t.msgpack %s > %t.expected
// RUN: isakit-ast %t.msgpack | diff %t.expected -
// RUN: isakit-ast < %t.msgpack | diff %t.expected -
// REQUIRES: aslref

type R of record { a: bits(4), b: integer };
type E of exception { code: integer };
type Color of enumeration { Red, Green, Blue };

var counter: integer = 0;
constant width: integer = 8;

func Add{N}(x: bits(N), y: bits(N)) => bits(N)
begin
  return x + y;
end;

func F(x: integer) => integer
begin
  return x;
end;

func F(x: bits(4)) => integer
begin
  return UInt(x);
end;

func Swap(a: integer, b: integer) => (integer, integer)
begin
  return (b, a);
end;

func main() => integer
begin
  var r = R { a = '0001', b = 2 };
  r.a[1] = '1';
  let z = Add{8}('00000001', '00000010');
  let w = ZeroExtend{16}(z);
  let i: integer{3} = 3;
  let s = z[i:0];
  let p = i IN {>= 2, -};
  let q = i IN {<= 7, 1..2};
  let m = z IN {'0000xxx1'};
  var (u, v) = Swap(1, 2);
  let c = if p then 1 else 2;
  var arr: array[[4]] of integer;
  arr[[0]] = 5;
  let col = Green;
  let x = 3.5 * 2.0;
  case r.b of
    when 1 => r.b = 3;
    when 2 => r.b = 4;
    otherwise => pass;
  end;
  for k = 0 to 3 do
    counter = counter + k;
  end;
  for k = 3 downto 0 do
    counter = counter - k;
  end;
  while counter > 100 do
    counter = counter - 1;
  end;
  repeat
    counter = counter + 1;
  until counter > 0;
  try
    throw E { code = 1 };
  catch
    when e: E => counter = e.code;
    otherwise => pass;
  end;
  assert counter >= 0;
  __debug__(u, v);
  println "done", c;
  return F(r.a) + F(r.b) + arr[[0]];
end;
