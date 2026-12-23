
namespace NonZero

open Isakit

/-- The compressed branch of `nonzero` on `a0` retires, and goes to the next
instruction when `a0` is zero and to the second return otherwise, when the
program is loaded at an even address. -/
theorem nonzero_branch (base : BitVec 64) (s : State) (e : MemEnv)
    (h_pc : s.PC = base) (h_even : base.getLsbD 0 = false) :
    let r := run base 1 s e
    r.outcome = .Retired ∧
    r.state.PC = if s.x10 = 0#64 then base + 2#64 else base + 4#64 := by
  have h_target : (base + 4#64).getLsbD 0 = false := by bv_decide
  subst h_pc
  simp only [run, stepi, stepAdvance, isakit_exec, w0000e111, h_target]
  by_cases h : s.x10 = 0#64 <;> simp [h]

end NonZero
