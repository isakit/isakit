namespace StepAdvancePcChecks

open Pc

def s0 : State := { (default : State) with PC := 100#64 }

def t0 : Isakit.Tape := { answers := [] }

#guard (stepAdvance s0 t0 0x00000003#32).state.PC == 104#64
#guard (stepAdvance s0 t0 0x00000003#32).state.X == 103#64

end StepAdvancePcChecks
