import Isakit
import Copy
import CopyWord
import AddWords
import TrailingZeros

/-!
Proofs with the program logic about two functions with models of their own. The
proof of `copy_word` uses the specification of `copy`, which it calls.
-/

open Isakit Isakit.AArch64 UserState

/-- The registers that `copy` leaves. -/
structure Same (s s' : State) : Prop where
  R : ∀ i, i ∉ [0#5, 1#5, 2#5, 3#5] → s'.R i = s.R i
  SP : s'.SP_EL0 = s.SP_EL0
  Z : s'.Z = s.Z
  control : Registers.control s' = Registers.control s

theorem Same.trans {s s' s'' : State} (h : Same s s') (h' : Same s' s'') :
    Same s s'' :=
  ⟨fun i hi => (h'.R i hi).trans (h.R i hi), h'.SP.trans h.SP, h'.Z.trans h.Z,
    h'.control.trans h.control⟩

theorem Same.preserved {s s' : State} (h : Same s s') : Preserved s s' where
  sp := h.SP
  x i a b := h.R i (by
    simp only [List.mem_cons, List.not_mem_nil, or_false, not_or]
    bv_omega)
  v i _ _ := by simp only [registers_v, h.Z]
  control := h.control

isakit_effects Copy
isakit_effects CopyWord assuming fun s => s.SCTLR_EL1.getLsbD 24 = false

namespace Copy

/-- A load needs a part of the memory, and the tactic fails without one. -/
example {base : BitVec 64} {s : State} {e : MemEnv} {post : State × MemEnv → Prop}
    (h_pc : s.PC = base + 4#64) (h_post : ∀ y, post y) (h : e ⊨ s.R 0#5 ↦[8] 0#8) :
    Reaches (code base) post (s, e) := by
  fail_if_success isakit_step
  exact .done (h_post _)

/-- A condition that does not follow from the hypotheses becomes a goal. -/
example {base : BitVec 64} {s : State} {e : MemEnv} (h_pc : s.PC = base + 20#64)
    (h : ∀ r : BitVec 64, r = s.R 30#5 → r.extractLsb' 55 9 = 0#9) :
    Reaches (code base) (fun y => y.1.PC = s.R 30#5) (s, e) := by
  isakit_step
  case side => exact h _ rfl
  exact .done rfl

/-- An iteration copies a byte, and leaves the loop after the last one. -/
theorem iteration {base : BitVec 64} (h_base : base < 0x7fffffffff0000#64)
    {s : State} {e : MemEnv} {b d : BitVec 8} {R : Assertion} {writable : Bool}
    (h_pc : s.PC = base + 4#64)
    (h : e ⊨ pointsTo (s.R 1#5) 8 b writable ⋆ (s.R 0#5 ↦[8] d) ⋆ R) :
    Reaches (code base) (fun y =>
      y.1.PC = (if s.R 2#5 = 1#64 then base + 20#64 else base + 4#64) ∧
      y.1.R 0#5 = s.R 0#5 + 1#64 ∧ y.1.R 1#5 = s.R 1#5 + 1#64 ∧
      y.1.R 2#5 = s.R 2#5 - 1#64 ∧ Same s y.1 ∧
      (y.2 ⊨ pointsTo (s.R 1#5) 8 b writable ⋆ (s.R 0#5 ↦[8] b) ⋆ R)) (s, e) := by
  isakit_step 4
  refine .done ⟨rfl, rfl, rfl, rfl, ⟨fun i hi => ?_, rfl, rfl, rfl⟩, ?_⟩
  · simp only [List.mem_cons, List.not_mem_nil, or_false, not_or] at hi
    simp [hi]
  · isakit_simp
    sep_exact h

/-- The loop copies the bytes at `x1` to `x0`. The bytes that it has copied are
in `R`. -/
theorem loop {base : BitVec 64} (h_base : base < 0x7fffffffff0000#64)
    (writable : Bool) (l : List (BitVec 8)) : ∀ (old : List (BitVec 8)) (s : State) (e : MemEnv)
      (R : Assertion), l ≠ [] → old.length = l.length → l.length < 2 ^ 64 →
      s.PC = base + 4#64 → s.R 2#5 = BitVec.ofNat 64 l.length →
      (e ⊨ bytes (s.R 1#5) l writable ⋆ bytes (s.R 0#5) old ⋆ R) →
      Reaches (code base) (fun y => y.1.PC = base + 20#64 ∧ Same s y.1 ∧
        (y.2 ⊨ bytes (s.R 1#5) l writable ⋆ bytes (s.R 0#5) l ⋆ R)) (s, e) := by
  induction l with
  | nil => intro _ _ _ _ h; exact (h rfl).elim
  | cons b l ih =>
    intro old s e R _ h_old h_len h_pc h_count h
    obtain _ | ⟨d, old⟩ := old
    · simp at h_old
    simp only [List.length_cons] at h_old h_len h_count
    rw [bytes_cons (s.R 1#5) b l _ (by omega), bytes_cons (s.R 0#5) d old _ (by omega),
      bytes_singleton, bytes_singleton] at h
    refine (iteration h_base h_pc (b := b) (d := d) (R := bytes (s.R 1#5 + 1#64) l writable ⋆
      bytes (s.R 0#5 + 1#64) old ⋆ R) (by sep_exact h)).seq ?_
    rintro ⟨s₁, e₁⟩ ⟨h_pc₁, h0, h1, h2, h_same, h₁⟩
    dsimp only at *
    have h_count₁ : s₁.R 2#5 = BitVec.ofNat 64 l.length := by
      rw [h2, h_count]; bv_omega
    rw [h_count] at h_pc₁
    rw [bytes_cons (s.R 1#5) b l _ (by omega), bytes_cons (s.R 0#5) b l _ (by omega),
      bytes_singleton, bytes_singleton]
    obtain _ | ⟨c, l⟩ := l
    · obtain rfl : old = [] := List.length_eq_zero_iff.mp (by simpa using h_old)
      exact .done ⟨by simpa using h_pc₁, h_same, by sep_exact h₁⟩
    · rw [ite_eq_right (by simp only [List.length_cons] at h_len ⊢; bv_omega)] at h_pc₁
      refine (ih old s₁ e₁ (pointsTo (s.R 1#5) 8 b writable ⋆ (s.R 0#5 ↦[8] b) ⋆ R) (by simp)
        (by omega) (by omega) h_pc₁ h_count₁ (by rw [h0, h1]; sep_exact h₁)).weaken ?_
      rintro ⟨s₂, e₂⟩ ⟨h_pc₂, h_same₂, h₂⟩
      rw [h0, h1] at h₂
      exact ⟨h_pc₂, h_same.trans h_same₂, by sep_exact h₂⟩

/-- `copy` copies the `x2` bytes at `x1`, which it only reads, to `x0`. -/
theorem copy_spec {base : BitVec 64} (h_base : base < 0x7fffffffff0000#64)
    (dst src : BitVec 64) (writable : Bool) (l old : List (BitVec 8))
    (h_old : old.length = l.length)
    (h_len : l.length < 2 ^ 64) :
    Function (code base) base 0
      (fun s => .pure (s.R 0#5 = dst ∧ s.R 1#5 = src ∧
        s.R 2#5 = BitVec.ofNat 64 l.length) ⋆ bytes src l writable ⋆ bytes dst old)
      (fun _ _ => bytes src l writable ⋆ bytes dst l) := by
  intro r R s e h_pc h_entry h
  simp only [isakit_exec] at h_pc
  have h_link := h_entry.link
  simp only [isakit_exec] at h_link
  have h_canonical := h_entry.canonical
  rw [Assertion.sep_assoc, MemEnv.Satisfies.pure_iff] at h
  obtain ⟨⟨rfl, rfl, h_count⟩, h⟩ := h
  have h_target : (base + 20#64).extractLsb' 55 9 = 0#9 := by bv_decide
  -- The return, from any state after the copy.
  have finish : ∀ (s' : State) (e' : MemEnv), s'.PC = base + 20#64 → Same s s' →
      (e' ⊨ bytes (s.R 1#5) l writable ⋆ bytes (s.R 0#5) l ⋆ owned (s.SP_EL0 - 0#64) 0 ⋆ R) →
      Reaches (code base) (fun y => Registers.pc y.1 = r ∧ Preserved s y.1 ∧
        (y.2 ⊨ (bytes (s.R 1#5) l writable ⋆ bytes (s.R 0#5) l) ⋆
          owned (Registers.sp s - BitVec.ofNat 64 0) 0 ⋆ R)) (s', e') := by
    intro s' e' h_pc' h_same h'
    have h_lr : s'.R 30#5 = r := (h_same.R _ (by decide)).trans h_link
    isakit_step
    exact .done ⟨rfl, Same.preserved ⟨h_same.R, h_same.SP, h_same.Z, h_same.control⟩, by sep_exact h'⟩
  by_cases h_empty : l = []
  · subst h_empty
    obtain rfl := List.length_eq_zero_iff.mp h_old
    have h2 : s.R 2#5 = 0#64 := h_count
    isakit_step
    exact finish _ _ rfl ⟨fun _ _ => rfl, rfl, rfl, rfl⟩ (by sep_exact h)
  · have h2 : ¬ BitVec.ofNat 64 l.length = 0#64 := by
      have := List.length_pos_iff.mpr h_empty
      bv_omega
    isakit_step
    refine Reaches.seq (loop h_base writable l old _ _ (owned (s.SP_EL0 - 0#64) 0 ⋆ R) h_empty
      h_old h_len rfl h_count (by sep_exact h)) ?_
    rintro ⟨s₁, e₁⟩ ⟨h_pc₁, h_same, h₁⟩
    exact finish s₁ e₁ h_pc₁ ⟨h_same.R, h_same.SP, h_same.Z, h_same.control⟩ (by sep_exact h₁)

end Copy

namespace CopyWord

/-- `copy_word` copies the 8 bytes at `x1` to `x0` with a call of `copy`, in any
code that contains both functions. It restores the frame pointer and the return
address because the call keeps the control register that decides the order of the
two in memory. -/
theorem copy_word_spec {c : Code State} {base : BitVec 64}
    (h_code : c.Contains (code base)) (h_copy : c.Contains (Copy.code (base - 24#64)))
    (h_low : 24#64 ≤ base) (h_base : base < 0x7fffffffff0000#64)
    (dst src : BitVec 64) (writable : Bool) (l old : List (BitVec 8))
    (h_old : old.length = 8) (h_len : l.length = 8) :
    Function c base 16
      (fun s => .pure (s.R 0#5 = dst ∧ s.R 1#5 = src ∧
        s.SCTLR_EL1.getLsbD 24 = false) ⋆ bytes src l writable ⋆ bytes dst old)
      (fun _ _ => bytes src l writable ⋆ bytes dst l) := by
  intro r R s e h_pc h_entry h
  have h_link := h_entry.link
  have h_aligned := h_entry.aligned
  have h_canonical := h_entry.canonical
  simp only [isakit_exec] at h_pc h_link h_aligned h ⊢
  rw [Assertion.sep_assoc, MemEnv.Satisfies.pure_iff] at h
  obtain ⟨⟨h0, h1, h_little⟩, h⟩ := h
  have h_target : (base - 24#64).extractLsb' 55 9 = 0#9 := by bv_decide
  obtain ⟨v, h⟩ := MemEnv.Satisfies.of_owned (w := 128) (a := s.SP_EL0 - 16#64)
    (R := bytes src l writable ⋆ bytes dst old ⋆ R) (by sep_exact h) (by decide)
    (by decide)
  refine Reaches.seq (mid := fun y => y.1.PC = base - 24#64 ∧
      y.1.R = update (update s.R 2#5 8#64) 30#5 (base + 12#64) ∧
      y.1.SP_EL0 = s.SP_EL0 - 16#64 ∧ y.1.Z = s.Z ∧
      Registers.control y.1 = Registers.control s ∧
      (y.2 ⊨ (s.SP_EL0 - 16#64 ↦[128] r ++ s.R 29#5) ⋆ bytes src l writable ⋆
        bytes dst old ⋆ R)) ?_ ?_
  · isakit_step 3
    exact .done ⟨rfl, rfl, rfl, rfl, rfl, by sep_exact h⟩
  rintro ⟨s₁, e₁⟩ ⟨h_pc₁, h_R₁, h_SP₁, h_Z₁, h_control₁, h₁⟩
  dsimp only at *
  refine Reaches.seq (((Copy.copy_spec (by bv_omega) dst src writable l old (by omega)
    (by omega)).contains h_copy) (base + 12#64)
    ((s.SP_EL0 - 16#64 ↦[128] r ++ s.R 29#5) ⋆ R) s₁ e₁ h_pc₁
    ⟨by simp [isakit_exec, h_R₁], by simp only [isakit_exec, h_SP₁]; bv_decide,
      by bv_decide⟩ ?_) ?_
  · rw [owned_zero, Assertion.emp_sep, Assertion.sep_assoc, MemEnv.Satisfies.pure_iff]
    exact ⟨⟨by simp [h_R₁, h0], by simp [h_R₁, h1], by simp [h_R₁, h_len]⟩,
      by sep_exact h₁⟩
  rintro ⟨s₂, e₂⟩ ⟨h_pc₂, h_pres, h₂⟩
  have h_SP₂ := h_pres.sp
  have h_x := h_pres.x
  have h_v := h_pres.v
  have h_little₂ : s₂.SCTLR_EL1.getLsbD 24 = false :=
    (congrArg (fun c => c.SCTLR_EL1.getLsbD 24)
      (h_pres.control.trans h_control₁)).trans h_little
  rw [owned_zero, Assertion.emp_sep] at h₂
  simp only [isakit_exec, h_SP₁] at h_pc₂ h_SP₂ h_x h_v h₂
  have h₃ : e₂ ⊨ (s.SP_EL0 - 16#64 ↦[128] r ++ s.R 29#5) ⋆ bytes src l writable ⋆
      bytes dst l ⋆ R := by sep_exact h₂
  isakit_step 2
  refine .done ⟨rfl, ⟨by simp only [isakit_exec], fun i a b => ?_, fun i a b => ?_,
    h_pres.control.trans h_control₁⟩, ?_⟩
  · have hi : i ≠ 30#5 := by bv_omega
    have hi' : i ≠ 2#5 := by bv_omega
    by_cases h29 : i = 29#5
    · subst h29
      simp [isakit_exec]
    · simp [isakit_exec, hi, h29, h_x i a b, h_R₁, hi']
  · simp only [isakit_exec, h_v i a b, h_Z₁]
  · sep_exact h₃.to_owned

/-- The program that holds both functions, for which `copy_word_spec` has no
hypotheses about the code. -/
theorem program_spec {base : BitVec 64} (h_low : 24#64 ≤ base)
    (h_base : base < 0x7fffffffff0000#64) (dst src : BitVec 64)
    (writable : Bool) (l old : List (BitVec 8)) (h_old : old.length = 8) (h_len : l.length = 8) :
    Function ((code base).union (Copy.code (base - 24#64))) base 16
      (fun s => .pure (s.R 0#5 = dst ∧ s.R 1#5 = src ∧
        s.SCTLR_EL1.getLsbD 24 = false) ⋆ bytes src l writable ⋆ bytes dst old)
      (fun _ _ => bytes src l writable ⋆ bytes dst l) := by
  refine copy_word_spec (Code.union_contains_left _ _)
    (Code.union_contains_right fun x => ?_) h_low h_base dst src writable l old h_old h_len
  by_cases h : x.1.PC - base < 20#64
  · exact .inr (Copy.code_none (by bv_omega))
  · exact .inl (code_none (by bv_omega))

end CopyWord

isakit_effects AddWords

/-- The 256 bits in `x0` to `x3`. -/
def low256 (s : State) : BitVec (64 + 64 + 64 + 64) :=
  s.R 3#5 ++ s.R 2#5 ++ s.R 1#5 ++ s.R 0#5

/-- `add_words` adds two numbers of 256 bits, and leaves the carry in `x8`. -/
theorem add_words_spec (base a₀ a₁ a₂ a₃ b₀ b₁ b₂ b₃ : BitVec 64) :
    Function (AddWords.code base) base 0
      (fun s => .pure ((s.R 0#5 = a₀ ∧ s.R 1#5 = a₁ ∧ s.R 2#5 = a₂ ∧ s.R 3#5 = a₃) ∧
        s.R 4#5 = b₀ ∧ s.R 5#5 = b₁ ∧ s.R 6#5 = b₂ ∧ s.R 7#5 = b₃))
      (fun _ s => .pure (low256 s = (a₃ ++ a₂ ++ a₁ ++ a₀) + (b₃ ++ b₂ ++ b₁ ++ b₀) ∧
        (s.R 8#5).toNat =
          (addCarry (a₃ ++ a₂ ++ a₁ ++ a₀) (b₃ ++ b₂ ++ b₁ ++ b₀) false).toNat)) := by
  intro r R s e h_pc h_entry h
  rw [MemEnv.Satisfies.pure_iff] at h
  obtain ⟨⟨⟨h0, h1, h2, h3⟩, h4, h5, h6, h7⟩, h⟩ := h
  have h_link := h_entry.link
  have h_canonical := h_entry.canonical
  simp only [isakit_exec] at h_pc h_link
  isakit_step 6
  refine .done ⟨rfl, by isakit_preserved, ?_⟩
  rw [MemEnv.Satisfies.pure_iff]
  refine ⟨⟨?_, ?_⟩, h⟩
  · isakit_words
    simp [low256]
  · isakit_words
    simp

/-! The effects of `rbit` and `clz` as operations of `BitVec`, in place of the loops of
the specification. -/

@[isakit_effect_of] theorem rbit_x0 (s : State) (e : MemEnv) :
    TrailingZeros.wdac00000 s e 0xdac00000#32 =
      { outcome := .Retired, state := { s with R := update s.R 0#5 (s.R 0#5).reverse }, env := e } := by
  unfold TrailingZeros.wdac00000
  extract_lets
  congr 3
  bv_decide

@[isakit_effect_of] theorem clz_x0 (s : State) (e : MemEnv) :
    TrailingZeros.wdac01000 s e 0xdac01000#32 =
      { outcome := .Retired, state := { s with R := update s.R 0#5 (s.R 0#5).clz }, env := e } := by
  unfold TrailingZeros.wdac01000
  extract_lets
  congr 3
  bv_decide

isakit_effects TrailingZeros

/-- `trailing_zeros` counts the zeros after the last one of `x0`. -/
theorem trailing_zeros_spec (base x : BitVec 64) :
    Function (TrailingZeros.code base) base 0 (fun s => .pure (s.R 0#5 = x))
      (fun _ s => .pure (s.R 0#5 = x.reverse.clz)) := by
  intro r R s e h_pc h_entry h
  rw [MemEnv.Satisfies.pure_iff] at h
  obtain ⟨h0, h⟩ := h
  have h_link := h_entry.link
  have h_canonical := h_entry.canonical
  simp only [isakit_exec] at h_pc h_link
  isakit_step 3
  refine .done ⟨rfl, by isakit_preserved, ?_⟩
  rw [MemEnv.Satisfies.pure_iff]
  exact ⟨by isakit_simp, h⟩

/-- error: TrailingZeros.wdac01000 has the effect clz_x0 already -/
#guard_msgs in
attribute [isakit_effect_of] clz_x0

/-! Registers that calls preserve, after a call and a write of a vector register. -/

example (s : State) (x : BitVec 2048) : Preserved s { s with Z := update s.Z 0#5 x } := by
  isakit_preserved
example (s s' : State) (x : BitVec 2048) (h : Preserved s s') :
    Preserved s { s' with Z := update s'.Z 0#5 x, R := update s'.R 1#5 0#64 } := by
  obtain ⟨h_sp, h_x, h_v, h_control⟩ := h
  simp only [isakit_exec] at h_sp h_x h_v
  isakit_preserved

-- The hypotheses that the effects assume, and flags in terms of the operands.
#check Copy.effect_f1000442
#check Copy.effect_54ffffa1
#check CopyWord.effect_a9bf7bfd

#print axioms CopyWord.program_spec
#print axioms add_words_spec
#print axioms trailing_zeros_spec
