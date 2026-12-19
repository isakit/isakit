namespace NonZero

open Isakit

/-- `nonzero` branches on `rdi` and reaches the return of its branch with 0 in
`rax` when `rdi` is zero and 1 otherwise, when the program is loaded at a
user address and the trap flag is clear. -/
theorem nonzero_spec (base : BitVec 64) (s : State) (m : Memory)
    (h_pc : s.RIP = base) (h_tf : s.RFLAGS.getLsbD 8 = false)
    (h_rep : s.Repeat_String_Operation = false)
    (h_msr : s.MSRLIST__In_Process = false)
    (h_base : base.extractLsb' 47 17 = 0#17)
    (h_base' : (base + 15#64).extractLsb' 47 17 = 0#17) :
    let r := run base 3 s m
    r.outcome = .Retired ∧
    r.state.RIP = (if s.GPR 7#5 = 0#64 then base + 7#64 else base + 13#64) ∧
    r.state.GPR 0#5 = (if s.GPR 7#5 = 0#64 then 0#64 else 1#64) := by
  -- The target of the branch is canonical.
  have c0 : (base + 8#64).getLsbD 47 = false := by bv_decide
  have c1 : (base + 8#64).extractLsb' 48 16 = 0#16 := by bv_decide
  subst h_pc
  by_cases h : s.GPR 7#5 = 0#64 <;>
    simp only [run, stepi, stepAdvance, isakit_exec, x4885ff, x7503, x31c0,
      xb801000000, h, h_tf, h_rep, h_msr, c0, c1]

end NonZero
