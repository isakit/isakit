
namespace Prog

open Isakit

/-- The first four instructions of `sum_pair` store the sum of the
doublewords at `x0` and `x0 + 8` at `x1`, and leave the other bytes of
memory. -/
theorem sum_pair_spec (base : BitVec 64) (s : State) (m : Memory)
    (h_pc : s.PC = base) :
    let r := run base 4 s m
    r.outcome = .Retired ∧ r.state.PC = base + 16#64 ∧
    r.env.read (s.R 1#5) 64 =
      m.read (s.R 0#5) 64 + m.read (s.R 0#5 + 8#64) 64 ∧
    ∀ a, 8 ≤ (a - s.R 1#5).toNat → r.env a = m a := by
  subst h_pc
  simp only [run, stepi, stepAdvance, isakit_exec, wf9400002, wf9400403,
    w8b030042, wf9000022, Isakit.update_apply, BitVec.reduceEq, reduceIte,
    true_and]
  refine ⟨?_, fun a h => Memory.write_apply_of_le h⟩
  exact Memory.read_write_same _ _ _ _ (by decide) (by decide)

end Prog
