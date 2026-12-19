namespace Padded

open Isakit

/-- The NOPs with an operand-size prefix of `padded`, which the encoding tree
has no forms of, retire and advance RIP by their lengths, and leave the
registers and the memory. -/
theorem padded_spec (base : BitVec 64) (s : State) (m : Memory)
    (h_pc : s.RIP = base) (h_tf : s.RFLAGS.getLsbD 8 = false)
    (h_rep : s.Repeat_String_Operation = false)
    (h_msr : s.MSRLIST__In_Process = false) :
    let r := run base 2 s m
    r.outcome = .Retired ∧ r.state.RIP = base + 8#64 ∧ r.state.GPR = s.GPR ∧
    r.env = m := by
  subst h_pc
  simp only [run, stepi, stepAdvance, isakit_exec, x6690, x660f1f440000, h_tf,
    h_rep, h_msr]

/-- The first byte of `invalid`, which is invalid in 64-bit mode, raises #UD
and leaves RIP at the instruction. -/
theorem invalid_spec (base : BitVec 64) (s : State) (m : Memory)
    (h_pc : s.RIP = base + 9#64) (h_tf : s.RFLAGS.getLsbD 8 = false) :
    let r := run base 1 s m
    r.outcome = .Exception_X86__Event ∧ r.payload_X86__Event.vector = 6#8 ∧
    r.state.RIP = base + 9#64 := by
  simp only [run, stepi, stepAdvance, h_pc, isakit_exec, x06, h_tf]

end Padded
