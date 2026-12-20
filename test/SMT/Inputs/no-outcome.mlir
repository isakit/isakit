// A root without an outcome, which a step relation rejects.
!OU = !isa.enum<"Outcome", ["Exception_Undef"]>
func.func @inc(%a: i64 {isa.input = "global:A"})
    -> (i64 {isa.output = "global:A"})
    attributes {isa.encoding = "00000001000000000000000000000000"} {
  %c = hw.constant 1 : i64
  %s = comb.add %a, %c : i64
  return %s : i64
}
func.func @udf()
    -> (!OU {isa.output = "outcome"})
    attributes {isa.encoding = "00000101000000000000000000000000"} {
  %o = isa.enum.constant "Exception_Undef" : !OU
  return %o : !OU
}
