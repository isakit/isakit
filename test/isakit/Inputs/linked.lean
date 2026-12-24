import Isakit
import Entry
import Address

/-!
Proofs about functions of an object file that refer to symbols. They hold for all
addresses at which a linker can place the symbols.
-/

open Isakit Isakit.AArch64 UserState

isakit_effects Entry assuming fun s => s.SCTLR_EL1.getLsbD 24 = false
isakit_effects Address

/-- `address` returns the address of the second word of `table`. -/
theorem address_spec (base : BitVec 64) (sym : Address.Symbols)
    (h_link : Address.Linked base sym) :
    Function (Address.code base sym) base 0 (fun _ => .emp)
      (fun _ s => .pure (s.R 0#5 = sym.table + 4#64)) := by
  intro r R s e h_pc h_entry h
  have h_ret := h_entry.link
  have h_canonical := h_entry.canonical
  rw [Assertion.emp_sep] at h
  simp only [isakit_exec] at h_pc h_ret
  isakit_step 4
  refine .done ⟨rfl, by isakit_preserved, ?_⟩
  rw [MemEnv.Satisfies.pure_iff]
  exact ⟨by isakit_simp, h⟩

/-- The kernel checks the steps of a program at a literal address. -/
example (sym : Address.Symbols) (h_link : Address.Linked 0x401008#64 sym) (s : State)
    (e : MemEnv) (h_pc : s.PC = 0x401008#64) :
    Reaches (Address.code 0x401008#64 sym) (fun y => y.1.PC = 0x401014#64 ∧
      y.1.R 0#5 = sym.table + 4#64) (s, e) := by
  isakit_step 3
  exact .done ⟨rfl, by isakit_simp⟩

/-- `entry` adds the second word of `table` and the word `other` to the result of
`callee`, of which the proof knows only the specification. -/
theorem entry_spec {c : Code State} {base : BitVec 64} {sym : Entry.Symbols}
    (h_code : c.Contains (Entry.code base sym)) (h_link : Entry.Linked base sym)
    (h_base : base < 0x7fffffffff0000#64) (h_low : sym.callee < 0x7fffffffff0000#64)
    (f x y other : BitVec 64)
    (h_callee : Function c sym.callee 0 (fun _ => .emp) (fun _ s => .pure (s.R 0#5 = f))) :
    Function c base 16
      (fun s => .pure (s.SCTLR_EL1.getLsbD 24 = false) ⋆ (sym.table + 8#64 ↦ᵣ[64] x) ⋆
        (sym.got_other ↦ᵣ[64] other) ⋆ (other ↦ᵣ[64] y))
      (fun _ s => .pure (s.R 0#5 = f + x + y) ⋆ (sym.table + 8#64 ↦ᵣ[64] x) ⋆
        (sym.got_other ↦ᵣ[64] other) ⋆ (other ↦ᵣ[64] y)) := by
  intro r R s e h_pc h_entry h
  have h_ret := h_entry.link
  have h_aligned := h_entry.aligned
  have h_canonical := h_entry.canonical
  simp only [isakit_exec] at h_pc h_ret h_aligned h ⊢
  rw [Assertion.sep_assoc, MemEnv.Satisfies.pure_iff] at h
  obtain ⟨h_little, h⟩ := h
  have h_target : sym.callee.extractLsb' 55 9 = 0#9 := by bv_decide
  obtain ⟨v, h⟩ := MemEnv.Satisfies.of_owned (w := 128) (a := s.SP_EL0 - 16#64)
    (R := (sym.table + 8#64 ↦ᵣ[64] x) ⋆ (sym.got_other ↦ᵣ[64] other) ⋆ (other ↦ᵣ[64] y) ⋆ R)
    (by sep_exact h) (by decide) (by decide)
  isakit_step 2
  refine (h_callee (base + 8#64) _ _ _ rfl
    ⟨by simp [isakit_exec], by simp only [isakit_exec]; bv_decide, by bv_decide⟩
    (by simpa [Assertion.emp_sep, owned_zero] using h)).seq ?_
  rintro ⟨s₁, e₁⟩ ⟨h_pc₁, h_kept, h₁⟩
  rw [owned_zero, Assertion.emp_sep, MemEnv.Satisfies.pure_iff] at h₁
  obtain ⟨h_f, h₁⟩ := h₁
  have h_little₁ : s₁.SCTLR_EL1.getLsbD 24 = false :=
    (congrArg (fun c => c.SCTLR_EL1.getLsbD 24) h_kept.control).trans h_little
  obtain ⟨h_sp, h_x, h_v, h_control⟩ := h_kept
  simp only [isakit_exec] at h_pc₁ h_sp h_x h_v h₁
  isakit_step 9
  refine .done ⟨rfl, by isakit_preserved, ?_⟩
  rw [Assertion.sep_assoc, MemEnv.Satisfies.pure_iff]
  exact ⟨by isakit_simp, by sep_exact h₁.to_owned⟩

#print axioms address_spec
#print axioms entry_spec
