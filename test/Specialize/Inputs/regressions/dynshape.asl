var R : bits(64);
var S : bits(64);

accessor Mem{N}(address: bits(8)) <=> value: bits(N)
begin
  getter
    return Zeros{N};
  end;

  setter
    pass;
  end;
end;

func instr_arb(instruction: bits(32))
begin
  let w : integer{8, 16, 32, 64} = 8 << UInt(instruction[1:0]);
  let x : bits(w) = ARBITRARY : bits(w);
  R = ZeroExtend{64}(x);
end;

func instr_mem(instruction: bits(32))
begin
  let w : integer{8, 16, 32, 64} = 8 << UInt(instruction[1:0]);
  S = ZeroExtend{64}(Mem{w}(instruction[15:8]));
end;

func main() => integer
begin
  return 0;
end;
