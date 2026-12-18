
namespace NonZero

open Isakit

/-- The branch of `nonzero` on `x0` retires, and leaves the PC at the next
instruction and `Branchtypetaken` unchanged when `x0` is zero, and
otherwise records a direct branch. -/
theorem nonzero_branch (base : BitVec 64) (s : State) (m : Memory)
    (h_pc : s.PC = base) :
    let r := run base 1 s m
    r.outcome = .Retired ∧ r.state.R = s.R ∧
    r.state.Branchtypetaken =
      (if (s.R 0#5 == 0#64) = true then s.Branchtypetaken else .BranchType_DIR) ∧
    ∃ t, r.state.PC = if (s.R 0#5 == 0#64) = true then base + 4#64 else t := by
  simp only [run, stepi, stepAdvance, isakit_exec, h_pc, wb5000040, true_and]
  exact ⟨_, rfl⟩

end NonZero
