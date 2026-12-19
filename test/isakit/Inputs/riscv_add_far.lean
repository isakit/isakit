
namespace Far

open Isakit

/-- The instruction of `add_far`, which is not compressed, adds 1000 to `a0`
and advances the PC by 4. -/
theorem add_far_spec (base : BitVec 64) (s : State) (m : Memory)
    (h_pc : s.PC = base) :
    let r := run base 1 s m
    r.outcome = .Retired ∧ r.state.x10 = s.x10 + 1000#64 ∧
    r.state.PC = base + 4#64 := by
  subst h_pc
  simp only [run, stepi, stepAdvance, isakit_exec, w3e850513]
  simp

end Far
