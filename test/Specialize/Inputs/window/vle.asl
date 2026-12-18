// An instruction set whose instructions have from one to five bytes, each
// executed from an instruction window of fifteen bytes.

var R : array[[4]] of bits(32);
var PC : bits(64);

func Execute(window : bits(120))
begin
  let opcode = window[7:0];
  let d = UInt(window[9:8]);
  let s = UInt(window[11:10]);
  if opcode == '00000001' then
    R[[d]] = R[[d]] + R[[s]];
    PC = PC + 2;
  elsif opcode == '00101001' then
    R[[d]] = R[[d]] - R[[s]];
    PC = PC + 2;
  elsif opcode == '00110001' then
    R[[d]] = R[[d]] XOR R[[s]];
    PC = PC + 2;
  elsif opcode == '00000101' then
    R[[0]] = R[[0]] + window[39:8];
    PC = PC + 5;
  elsif opcode == '10010000' then
    PC = PC + 1;
  elsif opcode == '11101011' then
    PC = PC + 2 + SignExtend{64}(window[15:8]);
  end;
end;
