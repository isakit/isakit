var R : array[[4]] of bits(16);
type Pair of record { a: bits(3), b: bits(8) };

func Read(address: bits(5)) => Pair
begin
  return Pair { a = Zeros{3}, b = Zeros{8} };
end;

func instr_cs(instruction: bits(32))
begin
  let p = Read(instruction[4:0]);
  let n = UInt(p.a) + 1;
  R[[0]] = ZeroExtend{16}(Ones{n});
  R[[1]] = ZeroExtend{16}(p.b);
end;

func main() => integer
begin
  return 0;
end;
