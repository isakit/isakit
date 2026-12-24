import Isakit
import Entry
import Compare

/-!
Proofs about functions of an object file that refer to symbols. They hold for all
addresses at which a linker can place the symbols.
-/

open Isakit Isakit.X86 UserState

isakit_effects Entry
isakit_effects Compare

/-- `compare` tells whether the first word of `table` is 5. -/
theorem compare_spec (base : BitVec 64) (sym : Compare.Symbols)
    (h_link : Compare.Linked base sym) (h_table : User sym.table 4) (x : BitVec 32) :
    Function (Compare.code base sym) base 0 (fun _ => sym.table ↦ᵣ[32] x)
      (fun _ s => .pure ((s.GPR 0#5).extractLsb' 0 8 = if x = 5#32 then 1#8 else 0#8) ⋆
        (sym.table ↦ᵣ[32] x)) := by
  intro r R s e h_pc h_entry h
  have ⟨h_run, _, h_user, h_ret⟩ := h_entry
  simp only [isakit_exec, BitVec.sub_zero, Nat.zero_add] at h_pc h h_user
  isakit_step 3
  refine .done ⟨rfl, by isakit_simp, by isakit_simp, by isakit_preserved, ?_⟩
  rw [Assertion.sep_assoc, MemEnv.Satisfies.pure_iff]
  refine ⟨?_, ?_⟩
  · isakit_simp
    bv_decide
  · have h : e ⊨ (s.GPR 4#5 ↦[64] r) ⋆ (sym.table ↦ᵣ[32] x) ⋆ owned (s.GPR 4#5) 0 ⋆ R := by
      sep_exact h
    simp only [isakit_exec, BitVec.sub_zero]
    sep_exact h.to_owned

/-- `entry` adds the second word of `table` and the word `other` to the result of
`callee`, of which the proof knows only the specification. -/
theorem entry_spec {c : Code State} {base : BitVec 64} {sym : Entry.Symbols}
    (h_code : c.Contains (Entry.code base sym)) (h_link : Entry.Linked base sym)
    (h_base : User base 31) (h_callee : User sym.callee 1) (h_table : User sym.table 16)
    (h_got : User sym.got_other 8) (f x y other : BitVec 64) (h_other : User other 8)
    (h_spec : Function c sym.callee 0 (fun _ => .emp) (fun _ s => .pure (s.GPR 0#5 = f))) :
    Function c base 16
      (fun _ => (sym.table + 8#64 ↦ᵣ[64] x) ⋆ (sym.got_other ↦ᵣ[64] other) ⋆
        (other ↦ᵣ[64] y))
      (fun _ s => .pure (s.GPR 0#5 = f + x + y) ⋆ (sym.table + 8#64 ↦ᵣ[64] x) ⋆
        (sym.got_other ↦ᵣ[64] other) ⋆ (other ↦ᵣ[64] y)) := by
  intro r R s e h_pc h_entry h
  have ⟨h_run, h_aligned, h_user, h_ret⟩ := h_entry
  simp only [isakit_exec] at h_pc h h_user h_aligned
  have h_split : owned (s.GPR 4#5 - 16#64) 16 =
      (owned (s.GPR 4#5 - 16#64) 8 ⋆ owned (s.GPR 4#5 - 8#64) 8) := by
    rw [show s.GPR 4#5 - 8#64 = s.GPR 4#5 - 16#64 + 8#64 by bv_omega]
    exact owned_add _ 8 8 (by decide)
  rw [h_split] at h
  have h_below : User (s.GPR 4#5 - 16#64) 8 := h_user.part (by bv_omega)
  have h_sp : (s.GPR 4#5 - 16#64).extractLsb' 0 4 = 8#4 := by bv_decide
  isakit_step 2
  refine Reaches.seq (h_spec (base + 9#64) ((s.GPR 4#5 ↦[64] r) ⋆
    owned (s.GPR 4#5 - 8#64) 8 ⋆ (sym.table + 8#64 ↦ᵣ[64] x) ⋆
    (sym.got_other ↦ᵣ[64] other) ⋆ (other ↦ᵣ[64] y) ⋆ R) _ e rfl
    ⟨by isakit_simp, by isakit_simp, by isakit_simp, ?_⟩ ?_) ?_
  · simp only [User] at *; bv_omega
  · rw [owned_zero, Assertion.emp_sep, Assertion.emp_sep]
    isakit_simp
    sep_exact h
  rintro ⟨s₁, e₁⟩ ⟨h_pc₁, h_run₁, h_sp₁, h_kept₁, h₁⟩
  rw [MemEnv.Satisfies.pure_iff, owned_zero, Assertion.emp_sep] at h₁
  obtain ⟨h_rax₁, h₁⟩ := h₁
  dsimp only at h_pc₁ h_run₁ h_sp₁ h_kept₁ h_rax₁ h₁
  isakit_simp at h_pc₁ h_sp₁ h₁
  have h_kept₁ := Preserved.trans (s := s) (by isakit_preserved) h_kept₁
  have h_top : User (s.GPR 4#5) 8 := h_user.part (by bv_omega)
  isakit_step 5
  refine .done ⟨rfl, by isakit_simp, by isakit_simp, h_kept₁.trans (by isakit_preserved), ?_⟩
  rw [Assertion.sep_assoc, MemEnv.Satisfies.pure_iff]
  refine ⟨by simp [BitVec.add_assoc], ?_⟩
  have h₁ : e₁ ⊨ (s.GPR 4#5 ↦[64] r) ⋆ owned (s.GPR 4#5 - 16#64) 8 ⋆
      owned (s.GPR 4#5 - 8#64) 8 ⋆ (sym.table + 8#64 ↦ᵣ[64] x) ⋆
      (sym.got_other ↦ᵣ[64] other) ⋆ (other ↦ᵣ[64] y) ⋆ R := by sep_exact h₁
  simp only [isakit_exec]
  rw [h_split]
  sep_exact h₁.to_owned

#print axioms compare_spec
#print axioms entry_spec
