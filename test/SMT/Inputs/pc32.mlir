// A root that does not write a PC of 32 bits, whose step adds 4 to it.
!O = !isa.enum<"Outcome", ["Retired"]>
func.func @copy(%pc: i32 {isa.input = "global:PC"})
    -> (!O {isa.output = "outcome"}, i32 {isa.output = "global:A"})
    attributes {isa.encoding = "00000001000000000000000000000000"} {
  %r = isa.enum.constant "Retired" : !O
  return %r, %pc : !O, i32
}
