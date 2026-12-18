namespace StepAdvanceChecks

open Model.Core

def s0 : State := { (default : State) with PC := 100#64 }

def t0 : Isakit.Tape := { answers := [] }

#guard (stepAdvance s0 t0 0x00000003#32).state.PC == 104#64
#guard (stepAdvance s0 t0 0x00000003#32).state.Branchtypetaken ==
  s0.Branchtypetaken
#guard (stepAdvance s0 t0 0x10000005#32).state.PC == 120#64
#guard (stepAdvance s0 t0 0x10000005#32).state.Branchtypetaken ==
  BranchType.BranchType_DIR
#guard (stepAdvance s0 t0 0x20000007#32).outcome == Outcome.Cut_Trap
#guard (stepAdvance s0 t0 0x20000007#32).state.PC == 100#64
#guard (stepAdvance s0 t0 0x20000007#32).payload_Trap == 7#4
#guard (stepAdvance s0 t0 0x30000000#32).outcome == Outcome.Undecoded
#guard (stepAdvance s0 t0 0x30000000#32).state.PC == 100#64

end StepAdvanceChecks
