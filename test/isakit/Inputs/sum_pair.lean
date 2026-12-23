
namespace Prog

open Isakit

/-- The first four instructions of `sum_pair` store the sum of the
doublewords at `x0` and `x0 + 8` at `x1`, leave the other bytes of memory,
and access only the 16 bytes at `x0` and the 8 bytes at `x1`. -/
theorem sum_pair_spec (base : BitVec 64) (s : State) (e : MemEnv)
    (h_pc : s.PC = base) (h_safe : e.safe)
    (h_read : Covers e.readable (s.R 0#5) 16)
    (h_write : Covers e.writable (s.R 1#5) 8) :
    let r := run base 4 s e
    r.outcome = .Retired ∧ r.state.PC = base + 16#64 ∧
    r.env.mem.read (s.R 1#5) 64 =
      e.mem.read (s.R 0#5) 64 + e.mem.read (s.R 0#5 + 8#64) 64 ∧
    (∀ a, 8 ≤ (a - s.R 1#5).toNat → r.env.mem a = e.mem a) ∧
    r.env.safe := by
  subst h_pc
  simp only [run, stepi, stepAdvance, isakit_exec, wf9400002, wf9400403,
    w8b030042, wf9000022, true_and]
  refine ⟨?_, fun a h => Memory.write_apply_of_le h,
    ⟨⟨h_safe, h_read.part (by bv_omega)⟩, h_read.part (by bv_omega)⟩, h_write⟩
  exact Memory.read_write_same _ _ _ _ (by decide) (by decide)

end Prog
