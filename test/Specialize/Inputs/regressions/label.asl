var R : array[[4]] of bits(8);
type Op of enumeration {OpA, OpB};

func instr_label(instruction: bits(32))
begin
  var t : array[[2]] of Op;
  t[[0]] = OpA;
  t[[1]] = OpB;
  var w : array[[2]] of integer{4, 8};
  w[[0]] = 4;
  w[[1]] = 8;
  let i = UInt(instruction[0]);
  let op = t[[i]];
  let n = w[[i]];
  let x = Ones{n};
  if op == OpA then
    R[[0]] = ZeroExtend{8}(x);
  else
    R[[0]] = ZeroExtend{8}(NOT x);
  end;
end;

func main() => integer
begin
  return 0;
end;
