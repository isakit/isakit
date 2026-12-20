// Roots without the outcome Retired, whose step relation keeps the state
// after the first step.
!OU = !isa.enum<"Outcome", ["Exception_Undef"]>
func.func @inc(%a: i64 {isa.input = "global:A"})
    -> (!OU {isa.output = "outcome"}, i64 {isa.output = "global:A"})
    attributes {isa.encoding = "00000001000000000000000000000000"} {
  %c = hw.constant 1 : i64
  %s = comb.add %a, %c : i64
  %o = isa.enum.constant "Exception_Undef" : !OU
  return %o, %s : !OU, i64
}
