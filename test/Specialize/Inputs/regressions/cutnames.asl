var R : array [[4]] of bits(8);

accessor Mem{N}(address: bits(4)) <=> value: bits(N)
begin
  getter
    return Zeros{N};
  end;

  setter
    pass;
  end;
end;

noreturn func Halt(code: bits(2))
begin
  unreachable;
end;

func instr_mv(instruction: bits(32))
begin
  let a = instruction[3:0];
  R[[1]] = Ones{8};
  if instruction[5:4] == '11' then
    Halt(instruction[7:6]);
  end;
  let v = Mem{8}(a);
  Mem{8}(a + 1) = v;
  R[[0]] = v;
end;

func main() => integer
begin
  return 0;
end;
