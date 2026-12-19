var R : bits(8);

// Writes all ones for the words whose low four bits are zero, which the
// encoding of the tree excludes, and bits of the word for the others.
func Execute(instr : bits(32))
begin
  if instr[3:0] == '0000' then
    R = '11111111';
  else
    R = instr[11:4];
  end;
end;
