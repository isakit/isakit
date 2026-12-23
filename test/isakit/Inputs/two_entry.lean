
namespace Two

open Isakit

/-- The branch of `two_entry` on `x0` retires, writes no general-purpose
register, records a direct branch when `x0` is zero, and otherwise leaves
the PC at the next instruction and `Branchtypetaken` unchanged. -/
theorem two_entry_branch (base : BitVec 64) (s : State) (e : MemEnv)
    (h_pc : s.PC = base + 0xfffffffffffffff8#64) :
    let r := run base 1 s e
    r.outcome = .Retired ∧ r.state.R = s.R ∧
    r.state.Branchtypetaken =
      (if (s.R 0#5 == 0#64) = true then .BranchType_DIR else s.Branchtypetaken) ∧
    ∃ t, r.state.PC =
      if (s.R 0#5 == 0#64) = true then t else base + 0xfffffffffffffffc#64 := by
  simp only [run, stepi, stepAdvance, isakit_exec, h_pc, wb4000040, true_and]
  exact ⟨_, rfl⟩

end Two
