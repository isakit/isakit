var PC : bits(64);
var Distance : bits(64);
var IsRex : boolean;

// Subtracts two addresses computed from the PC, and tests the high bits of
// the low byte of the word, which the encoding of the root fixes.
func Execute(instr : bits(32))
begin
  let next = PC + 4;
  let operand = PC + 1;
  Distance = next - operand;
  IsRex = (instr[7:0] AND '11110000') == '01000000';
end;
