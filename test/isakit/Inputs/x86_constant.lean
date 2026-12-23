namespace Constant

open Isakit

/-- The first instruction of `constant` loads the quadword in the 16 bytes
before the function, when they are aligned and at user addresses and the trap
flag is clear. -/
theorem constant_spec (base : BitVec 64) (s : State) (e : MemEnv)
    (h_pc : s.RIP = base) (h_tf : s.RFLAGS.getLsbD 8 = false)
    (h_rep : s.Repeat_String_Operation = false)
    (h_msr : s.MSRLIST__In_Process = false)
    (h_align : (base - 16#64).extractLsb' 0 4 = 0#4)
    (h_first : (base - 16#64).extractLsb' 47 17 = 0#17)
    (h_last : (base - 1#64).extractLsb' 47 17 = 0#17) :
    let r := run base 1 s e
    r.outcome = .Retired ∧
    (r.state.ZMM 0#5).extractLsb' 0 128 =
      e.mem.read (base - 16#64) 128 := by
  have a0 : (base - 16#64).getLsbD 47 = false := by bv_decide
  have a1 : (base - 16#64).extractLsb' 48 16 = 0#16 := by
    bv_decide
  have a2 : (base - 1#64).getLsbD 47 = false := by bv_decide
  have a3 : (base - 1#64).extractLsb' 48 16 = 0#16 := by
    bv_decide
  subst h_pc
  simp only [run, stepi, stepAdvance, isakit_exec, x660f6f05e8ffffff, h_tf,
    h_rep, h_msr, h_align, a0, a1, a2, a3, true_and]
  bv_decide

end Constant
