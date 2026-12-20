// A read of Mem whose width is not a number of bytes, which a flat memory
// does not answer.
!O = !isa.enum<"Outcome", ["Retired"]>
!D = !hw.struct<write: i1>
func.func @load(%b: i64 {isa.input = "global:B"})
    -> (!O {isa.output = "outcome"}, i12 {isa.output = "global:A"})
    attributes {isa.encoding = "00000100000000000000000000000000"} {
  %f = hw.constant 0 : i1
  %d = hw.struct_create (%f) : !D
  %v = isa.cut @Mem(%b, %d) parameters [12] : (i64, !D) -> i12
  %r = isa.enum.constant "Retired" : !O
  return %r, %v : !O, i12
}
