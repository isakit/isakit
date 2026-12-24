import Isakit
import Increment
import Twice
import Take
import Save
import SubWords

/-!
Proofs with the program logic about two functions that follow the System V
calling convention, with models of their own. The proof of `increment_twice`
uses the specification of `increment`, which it calls twice.
-/

open Isakit Isakit.X86 UserState

isakit_effects Increment
isakit_effects Twice
isakit_effects Take
isakit_effects Save
isakit_effects SubWords

/-- `increment` returns its argument plus one. -/
theorem increment_spec (base n : BitVec 64) :
    Function (Increment.code base) base 0 (fun s => .pure (s.GPR 7#5 = n))
      (fun _ s' => .pure (s'.GPR 0#5 = n + 1#64)) := by
  intro r R s e h_pc h_entry h
  rw [MemEnv.Satisfies.pure_iff] at h
  obtain ⟨h_n, h⟩ := h
  have ⟨h_run, _, h_user, h_ret⟩ := h_entry
  simp only [isakit_exec, BitVec.sub_zero, Nat.zero_add] at h_pc h h_user
  isakit_step 2
  refine .done ⟨rfl, by isakit_simp, by isakit_simp, by isakit_preserved, ?_⟩
  rw [MemEnv.Satisfies.pure_iff]
  exact ⟨by simp, h.to_owned⟩

/-- `increment_twice` returns its argument plus two, in any code that contains
both functions. -/
theorem increment_twice_spec {c : Code State} {base : BitVec 64}
    (h_code : c.Contains (Twice.code base))
    (h_inc : c.Contains (Increment.code (base - 5#64))) (h_low : 5#64 ≤ base)
    (h_base : User base 22) (n : BitVec 64) :
    Function c base 16 (fun s => .pure (s.GPR 7#5 = n))
      (fun _ s' => .pure (s'.GPR 0#5 = n + 2#64)) := by
  intro r R s e h_pc h_entry h
  rw [MemEnv.Satisfies.pure_iff] at h
  obtain ⟨h_n, h⟩ := h
  have ⟨h_run, h_aligned, h_user, h_ret⟩ := h_entry
  simp only [isakit_exec] at h_pc h h_user h_aligned
  have h_target : User (base - 5#64) 1 := by simp only [User] at *; bv_omega
  have h_split : owned (s.GPR 4#5 - 16#64) 16 =
      (owned (s.GPR 4#5 - 16#64) 8 ⋆ owned (s.GPR 4#5 - 8#64) 8) := by
    rw [show s.GPR 4#5 - 8#64 = s.GPR 4#5 - 16#64 + 8#64 by bv_omega]
    exact owned_add _ 8 8 (by decide)
  rw [h_split] at h
  -- The stack below the frame at a call.
  have h_below : User (s.GPR 4#5 - 16#64) 8 := h_user.part (by bv_omega)
  have h_sp : (s.GPR 4#5 - 16#64).extractLsb' 0 4 = 8#4 := by bv_decide
  isakit_step 2
  refine Reaches.seq ((increment_spec (base - 5#64) n).contains h_inc (base + 9#64)
    ((s.GPR 4#5 ↦[64] r) ⋆ owned (s.GPR 4#5 - 8#64) 8 ⋆ R) _ e rfl ⟨?_, ?_, ?_, ?_⟩ ?_) ?_
  · isakit_simp
  · isakit_simp
  · isakit_simp
  · simp only [User] at *; bv_omega
  · rw [MemEnv.Satisfies.pure_iff, owned_zero, Assertion.emp_sep]
    refine ⟨by isakit_simp, ?_⟩
    isakit_simp
    sep_exact h
  rintro ⟨s₁, e₁⟩ ⟨h_pc₁, h_run₁, h_sp₁, h_kept₁, h₁⟩
  rw [MemEnv.Satisfies.pure_iff, owned_zero, Assertion.emp_sep] at h₁
  obtain ⟨h_rax₁, h₁⟩ := h₁
  dsimp only at h_pc₁ h_run₁ h_sp₁ h_kept₁ h_rax₁ h₁
  isakit_simp at h_pc₁ h_sp₁ h₁
  have h_kept₁ := Preserved.trans (s := s) (by isakit_preserved) h_kept₁
  isakit_step 2
  -- The second call.
  refine Reaches.seq ((increment_spec (base - 5#64) (n + 1#64)).contains h_inc
    (base + 17#64) ((s.GPR 4#5 ↦[64] r) ⋆ owned (s.GPR 4#5 - 8#64) 8 ⋆ R) _ e₁ rfl
    ⟨by isakit_simp, by isakit_simp, by isakit_simp, ?_⟩ ?_) ?_
  · simp only [User] at *; bv_omega
  · rw [MemEnv.Satisfies.pure_iff, owned_zero, Assertion.emp_sep]
    refine ⟨by isakit_simp, ?_⟩
    isakit_simp
    sep_exact h₁
  rintro ⟨s₂, e₂⟩ ⟨h_pc₂, h_run₂, h_sp₂, h_kept₂, h₂⟩
  rw [MemEnv.Satisfies.pure_iff, owned_zero, Assertion.emp_sep] at h₂
  obtain ⟨h_rax₂, h₂⟩ := h₂
  dsimp only at h_pc₂ h_run₂ h_sp₂ h_kept₂ h_rax₂ h₂
  isakit_simp at h_pc₂ h_sp₂ h₂
  have h_kept₂ := (h_kept₁.trans (by isakit_preserved)).trans h_kept₂
  have h_top : User (s.GPR 4#5) 8 := h_user.part (by bv_omega)
  isakit_step 2
  refine .done ⟨rfl, by isakit_simp, by isakit_simp, h_kept₂.trans (by isakit_preserved), ?_⟩
  rw [MemEnv.Satisfies.pure_iff]
  refine ⟨by simp [h_rax₂, BitVec.add_assoc], ?_⟩
  simp only [isakit_exec]
  rw [h_split]
  have h₂ : e₂ ⊨ (s.GPR 4#5 ↦[64] r) ⋆ owned (s.GPR 4#5 - 16#64) 8 ⋆
      owned (s.GPR 4#5 - 8#64) 8 ⋆ R := by sep_exact h₂
  sep_exact h₂.to_owned

/-- The program that holds both functions. -/
theorem program_spec {base : BitVec 64} (h_low : 5#64 ≤ base) (h_base : User base 22)
    (n : BitVec 64) :
    Function ((Twice.code base).union (Increment.code (base - 5#64))) base 16
      (fun s => .pure (s.GPR 7#5 = n)) (fun _ s' => .pure (s'.GPR 0#5 = n + 2#64)) := by
  refine increment_twice_spec (Code.union_contains_left _ _)
    (Code.union_contains_right fun x => ?_) h_low h_base n
  by_cases h : x.1.RIP - base < 22#64
  · exact .inr (Increment.code_none (by bv_omega))
  · exact .inl (Twice.code_none (by bv_omega))

/-! `take` reads and replaces the value at RDX when RSI is less than RDI. The
hypotheses decide the branch, and the assertion about the memory survives the
instructions that choose the value of a flag. -/

theorem take_spec {base v : BitVec 64} {s : State} {e : MemEnv} {R : Assertion}
    (h_pc : s.RIP = base) (h_run : Running s) (h_base : User base 32)
    (h_user : User (s.GPR 2#5) 8) (h_less : s.GPR 6#5 < s.GPR 7#5)
    (h : e ⊨ (s.GPR 2#5 ↦[64] v) ⋆ R) :
    Reaches (Take.code base) (fun y => y.1.GPR 0#5 = v ∧
      (y.2 ⊨ (s.GPR 2#5 ↦[64] s.GPR 6#5) ⋆ R)) (s, e) := by
  isakit_step 6
  exact .done ⟨by isakit_simp, h⟩

theorem take_none {base : BitVec 64} {s : State} {e : MemEnv} {P : Assertion}
    (h_pc : s.RIP = base) (h_run : Running s) (h_base : User base 32)
    (h_less : ¬ s.GPR 6#5 < s.GPR 7#5) (h : e ⊨ P) :
    Reaches (Take.code base) (fun y => y.1.GPR 0#5 = 0#64 ∧ (y.2 ⊨ P)) (s, e) := by
  isakit_step 3
  exact .done ⟨by isakit_simp, h⟩

/-- `save` stores the lesser operand of a comparison before it at a scaled index,
and restores RBX from the stack. -/
theorem save_spec {base v w : BitVec 64} {s : State} {e : MemEnv} {R : Assertion}
    (h_pc : s.RIP = base) (h_run : Running s) (h_base : User base 32)
    (h_stack : User (s.GPR 4#5 - 8#64) 8)
    (h_user : User (s.GPR 2#5 + s.GPR 1#5 <<< 3) 8)
    (h : e ⊨ (s.GPR 4#5 - 8#64 ↦[64] w) ⋆ (s.GPR 2#5 + 8#64 * s.GPR 1#5 ↦[64] v) ⋆ R) :
    Reaches (Save.code base) (fun y => y.1.GPR 3#5 = s.GPR 3#5 ∧ y.1.GPR 4#5 = s.GPR 4#5 ∧
      (y.2 ⊨ (s.GPR 2#5 + s.GPR 1#5 <<< 3 ↦[64]
        if s.RFLAGS.getLsbD 0 = true then s.GPR 6#5 else s.GPR 7#5) ⋆
        (s.GPR 4#5 - 8#64 ↦[64] s.GPR 3#5) ⋆ R)) (s, e) := by
  isakit_step 5
  exact .done ⟨by isakit_simp, by isakit_simp, by sep_exact h⟩

/-- An iteration of REP STOSB other than the last leaves the PC and the string
instruction in progress. -/
theorem stosb {base : BitVec 64} {s : State} {e : MemEnv} {v : BitVec 8} {R : Assertion}
    (h_pc : s.RIP = base + 13#64) (h_run : Repeating s) (h_user : User (s.GPR 7#5) 1)
    (h_count : 1#64 < s.GPR 1#5) (h : e ⊨ (s.GPR 7#5 ↦[8] v) ⋆ R) :
    Reaches (Save.code base) (fun y => y.1.RIP = base + 13#64 ∧ Repeating y.1 ∧
      y.1.GPR 1#5 = s.GPR 1#5 - 1#64 ∧ y.1.GPR 7#5 = s.GPR 7#5 + 1#64 ∧
      (y.2 ⊨ (s.GPR 7#5 ↦[8] (s.GPR 0#5).extractLsb' 0 8) ⋆ R)) (s, e) := by
  have h_some : ¬ s.GPR 1#5 = 0#64 := by bv_omega
  have h_more : ¬ s.GPR 1#5 = 1#64 := by bv_omega
  isakit_step
  exact .done ⟨by isakit_simp, by isakit_simp, by isakit_simp, by isakit_simp, h⟩

/-- `sub_words` subtracts numbers of 256 bits, and RAX has all bits set when the
difference borrows. -/
theorem sub_words_spec {base : BitVec 64} {s : State} {e : MemEnv}
    (h_pc : s.RIP = base) (h_run : Running s) :
    let a := s.GPR 1#5 ++ s.GPR 2#5 ++ s.GPR 6#5 ++ s.GPR 7#5
    let b := s.GPR 11#5 ++ s.GPR 10#5 ++ s.GPR 9#5 ++ s.GPR 8#5
    Reaches (SubWords.code base) (fun y =>
      y.1.GPR 1#5 ++ y.1.GPR 2#5 ++ y.1.GPR 6#5 ++ y.1.GPR 7#5 = a - b ∧
      y.1.GPR 0#5 = if subBorrow a b false = true then 0xffffffffffffffff#64 else 0#64)
      (s, e) := by
  intro a b
  isakit_step 5
  refine .done ⟨?_, ?_⟩
  · simp only [a, b]
    isakit_words
    simp
  · simp only [a, b]
    isakit_words
    isakit_simp
    generalize subBorrow _ _ _ = c
    cases c <;> rfl

/-- A store needs memory that the program may write. -/
example {base v : BitVec 64} {s : State} {e : MemEnv} {post : State × MemEnv → Prop}
    (h_pc : s.RIP = base + 14#64) (h_run : Running s) (h_user : User (s.GPR 2#5) 8)
    (h : e ⊨ s.GPR 2#5 ↦ᵣ[64] v) (h_post : ∀ y, post y) :
    Reaches (Take.code base) post (s, e) := by
  fail_if_success isakit_step
  exact .done (h_post _)

-- The hypotheses that the effects assume.
#check Twice.effect_c3
#check Twice.effect_c78948
#check Take.effect_fe3948
set_option isakit.pp.fields true in
#check Take.effect_fe3948

#print axioms program_spec
#print axioms sub_words_spec
