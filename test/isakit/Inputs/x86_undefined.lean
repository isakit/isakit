namespace Undefined

open Isakit

/-- IMUL leaves ZF undefined, so the environment decides the byte that SETE
writes after it, and either value is possible. -/
theorem undefined_spec (base : BitVec 64) (s : State) (h_pc : s.RIP = base)
    (h_tf : s.RFLAGS.getLsbD 8 = false)
    (h_rep : s.Repeat_String_Operation = false)
    (h_msr : s.MSRLIST__In_Process = false) (e : MemEnv) (zero : Bool) :
    ∃ choices, let r := run base 2 s { e with choices := choices }
      r.outcome = .Retired ∧
      (r.state.GPR 1#5).getLsbD 0 = zero := by
  refine ⟨fun _ => zero.toNat, ?_⟩
  subst h_pc
  cases zero <;>
    simp only [run, stepi, stepAdvance, isakit_exec, x480fafc3, x0f94c1, h_tf,
      h_rep, h_msr] <;>
    simp

end Undefined
