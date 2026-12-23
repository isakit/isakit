!O = !isa.enum<"Outcome", ["Retired"]>

!B = !isa.enum<"BranchType", ["BranchType_DIR", "BranchType_UNKNOWN"]>

module attributes {isa.state = [{path = "_PC", type = i64},
                                {path = "Branchtypetaken", type = !B}]} {
func.func @jump(%pc: i64 {isa.input = "global:_PC"},
                %imm: i4 {isa.input = "encoding[3:0]"})
    -> (!O {isa.output = "outcome"}, i64 {isa.output = "global:_PC"})
    attributes {isa.encoding = "0001000000000000000000000000xxxx"} {
  %wide = arith.extui %imm : i4 to i64
  %target = comb.add %pc, %wide : i64
  %r = isa.enum.constant "Retired" : !O
  return %r, %target : !O, i64
}
}
