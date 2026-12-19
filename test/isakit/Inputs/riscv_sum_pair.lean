
namespace Prog

open Isakit

/-- The first four instructions of `sum_pair`, which are compressed, store the
sum of the doublewords at `a0` and `a0 + 8` at `a1`, and leave the other bytes
of memory, when `a0` and `a1` are aligned to 8 bytes. -/
theorem sum_pair_spec (base : BitVec 64) (s : State) (m : Memory)
    (h_pc : s.PC = base) (h_a0 : s.x10.extractLsb' 0 3 = 0#3)
    (h_a1 : s.x11.extractLsb' 0 3 = 0#3) :
    let r := run base 4 s m
    r.outcome = .Retired ∧ r.state.PC = base + 8#64 ∧
    r.env.read s.x11 64 =
      m.read s.x10 64 + m.read (s.x10 + 8#64) 64 ∧
    ∀ a, 8 ≤ (a - s.x11).toNat → r.env a = m a := by
  -- The accesses at aligned addresses stay in their pages.
  have h_a8 : (s.x10 + 8#64).extractLsb' 0 3 = 0#3 := by bv_decide
  have h_p0 : s.x10.extractLsb' 12 52 = (s.x10 + 7#64).extractLsb' 12 52 := by
    bv_decide
  have h_p8 : (s.x10 + 8#64).extractLsb' 12 52 =
      (s.x10 + 15#64).extractLsb' 12 52 := by bv_decide
  have h_p1 : s.x11.extractLsb' 12 52 = (s.x11 + 7#64).extractLsb' 12 52 := by
    bv_decide
  subst h_pc
  simp only [run, stepi, stepAdvance, isakit_exec, w00006110, w00006514,
    w00009636, w0000e190, h_a0, h_a8, h_a1, h_p0, h_p8, h_p1, true_and]
  refine ⟨?_, fun a h => Memory.write_apply_of_le h⟩
  exact Memory.read_write_same _ _ _ _ (by decide) (by decide)

end Prog
