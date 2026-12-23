namespace Prog

open Isakit

/-- The first three instructions of `sum_pair` load the quadwords at `rdi` and
`rdi + 8`, store their sum at `rsi` and leave it in `rax`, and access only the
16 bytes at `rdi` and the 8 bytes at `rsi`, when the accesses are at user
addresses, which are canonical, and the trap and alignment-check flags are
clear. -/
theorem sum_pair_spec (base : BitVec 64) (s : State) (e : MemEnv)
    (h_pc : s.RIP = base) (h_tf : s.RFLAGS.getLsbD 8 = false)
    (h_ac : s.RFLAGS.getLsbD 18 = false)
    (h_rep : s.Repeat_String_Operation = false)
    (h_msr : s.MSRLIST__In_Process = false)
    (h_rdi : (s.GPR 7#5).extractLsb' 47 17 = 0#17)
    (h_rdi' : (s.GPR 7#5 + 15#64).extractLsb' 47 17 = 0#17)
    (h_rsi : (s.GPR 6#5).extractLsb' 47 17 = 0#17)
    (h_rsi' : (s.GPR 6#5 + 7#64).extractLsb' 47 17 = 0#17) (h_safe : e.safe)
    (h_read : Covers e.readable (s.GPR 7#5) 16)
    (h_write : Covers e.writable (s.GPR 6#5) 8) :
    let r := run base 3 s e
    r.outcome = .Retired ∧ r.state.RIP = base + 10#64 ∧
    r.state.GPR 0#5 =
      e.mem.read (s.GPR 7#5) 64 + e.mem.read (s.GPR 7#5 + 8#64) 64 ∧
    r.env.mem.read (s.GPR 6#5) 64 =
      e.mem.read (s.GPR 7#5) 64 + e.mem.read (s.GPR 7#5 + 8#64) 64 ∧
    r.env.safe := by
  -- The first and last bytes of each access are canonical.
  have a0 : (s.GPR 7#5).getLsbD 47 = false := by bv_decide
  have a1 : (s.GPR 7#5).extractLsb' 48 16 = 0#16 := by bv_decide
  have a2 : (s.GPR 7#5 + 7#64).getLsbD 47 = false := by bv_decide
  have a3 : (s.GPR 7#5 + 7#64).extractLsb' 48 16 = 0#16 := by bv_decide
  have a4 : (s.GPR 7#5 + 8#64).getLsbD 47 = false := by bv_decide
  have a5 : (s.GPR 7#5 + 8#64).extractLsb' 48 16 = 0#16 := by bv_decide
  have a6 : (s.GPR 7#5 + 15#64).getLsbD 47 = false := by bv_decide
  have a7 : (s.GPR 7#5 + 15#64).extractLsb' 48 16 = 0#16 := by bv_decide
  have b0 : (s.GPR 6#5).getLsbD 47 = false := by bv_decide
  have b1 : (s.GPR 6#5).extractLsb' 48 16 = 0#16 := by bv_decide
  have b2 : (s.GPR 6#5 + 7#64).getLsbD 47 = false := by bv_decide
  have b3 : (s.GPR 6#5 + 7#64).extractLsb' 48 16 = 0#16 := by bv_decide
  -- ADD computes the sum with the carry and the overflow in 66 bits.
  have add : ∀ x y : BitVec 64,
      BitVec.extractLsb' 0 64 (0#2 ++ x + (0#2 ++ y)) = x + y := by
    intro x y
    bv_decide
  subst h_pc
  simp only [run, stepi, stepAdvance, isakit_exec, x488b07, x48034708, x488906,
    h_tf, h_ac, h_rep, h_msr, a0, a1, a2, a3, a4, a5, a6, a7, b0, b1, b2, b3,
    add, true_and]
  refine ⟨?_, ⟨⟨h_safe, h_read.part (by bv_omega)⟩,
    h_read.part (by bv_omega)⟩, h_write⟩
  exact Memory.read_write_same _ _ _ _ (by decide) (by decide)

end Prog
