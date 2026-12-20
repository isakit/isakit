// A branch that writes the PC in a model without Branchtypetaken, whose
// steps cannot advance the PC past the other roots.
!O = !isa.enum<"Outcome", ["Retired"]>
func.func @jump(%pc: i64 {isa.input = "global:PC"})
    -> (!O {isa.output = "outcome"}, i64 {isa.output = "global:PC"})
    attributes {isa.encoding = "00000010000000000000000000000000"} {
  %c8 = hw.constant 8 : i64
  %t = comb.add %pc, %c8 : i64
  %r = isa.enum.constant "Retired" : !O
  return %r, %t : !O, i64
}
