import Isakit

open Isakit

/-- Code that adds 3 to its second number while it counts the first down. -/
def count : Code (Nat × Nat) := fun
  | ((0, _), _) => none
  | ((n + 1, m), e) => some ((n, m + 3), e)

/-- The loop rule, with the number of iterations left as the measure. -/
example (n m : Nat) (e : MemEnv) :
    Reaches count (fun y => y.1 = (0, m + 3 * n)) ((n, m), e) := by
  refine Reaches.countdown (fun k y => y.1.1 = k ∧ y.1.2 + 3 * k = m + 3 * n) n
    ⟨rfl, rfl⟩ ?_
  rintro k ⟨⟨a, b⟩, e'⟩ ⟨h, h'⟩
  dsimp only at h h'
  subst h
  cases a with
  | zero => exact .done (.inl (by simp at h' ⊢; exact h'))
  | succ a =>
    exact .step rfl (.done (.inr ⟨a, by omega, rfl, by dsimp only; omega⟩))

/-- Code that never stops reaches nothing. -/
example (x : Unit × MemEnv) : ¬ Reaches (fun x => some x) (fun _ => False) x := by
  intro h
  induction h with
  | done h => exact h
  | step _ _ ih => exact ih

/-- A quadword is two doublewords, and a store to one keeps the other. -/
example (e : MemEnv) (a : BitVec 64) (x y z : BitVec 64) (R : Assertion)
    (h : e ⊨ (a ↦[128] x ++ y) ⋆ R) :
    (e.stored a 64 z).mem.read a 128 = x ++ z := by
  have split : ∀ lo : BitVec 64,
      (a ↦[128] x ++ lo) = ((a ↦[64] lo) ⋆ (a + 8#64 ↦[64] x)) :=
    fun lo => pointsTo_append a lo x true (by decide) (by decide)
  rw [split] at h
  have h' : e ⊨ (a ↦[64] y) ⋆ (a + 8#64 ↦[64] x) ⋆ R := by sep_exact h
  have h'' := h'.store z
  have : e.stored a 64 z ⊨ (a ↦[128] x ++ z) ⋆ R := by rw [split]; sep_exact h''
  exact this.load.1

/-- An assertion holds only if every access was allowed. -/
example (e : MemEnv) (a : BitVec 64) (P : Assertion) (h : ¬ e.readable a) :
    ¬ (e.loaded a 8 ⊨ P) := by
  rintro ⟨⟨-, h'⟩, -⟩
  exact h (by simpa using h' 0 (by decide))

/-- Writable memory serves a function that only reads, for which the function
gives the memory back as writable when its specification holds for both values
of the flag. -/
example {σ : Type} [AArch64.Registers σ] (c : Code σ) (entry a : BitVec 64)
    (v : BitVec 64)
    (h : ∀ writable, AArch64.Function c entry 0 (fun _ => pointsTo a 64 v writable)
      fun _ _ => pointsTo a 64 v writable) :
    AArch64.Function c entry 32 (fun _ => a ↦[64] v) fun _ _ => owned a 8 :=
  (h true).weaken (by decide) (by decide) (fun _ _ => id)
    fun _ _ _ _ => owned_of_pointsTo

/-- A caller uses what it knows of the argument to simplify the result. -/
example {σ : Type} [AArch64.Registers σ] (c : Code σ) (entry : BitVec 64)
    (h : AArch64.Function c entry 0 (fun _ => .emp) fun s s' =>
      .pure (AArch64.Registers.x s' 0#5 = AArch64.Registers.x s 0#5 + 1#64)) :
    AArch64.Function c entry 0 (fun s => .pure (AArch64.Registers.x s 0#5 = 5#64))
      fun _ s' => .pure (AArch64.Registers.x s' 0#5 = 6#64) := by
  refine h.weaken (Nat.le_refl _) (by decide) (fun _ _ hk => hk.2) ?_
  rintro s s' ⟨_, hp, _⟩ _ k hk
  exact ⟨by rw [hk.1, hp]; rfl, hk.2⟩

example (e : MemEnv) (a : BitVec 64) (v : BitVec 32) (R : Assertion)
    (h : e ⊨ (a ↦[32] v) ⋆ R) : e ⊨ (a ↦ᵣ[32] v) ⋆ R := h.read_only

/-- The parts of a specification bind closer than its connectives. -/
example (e : MemEnv) (a : BitVec 64) (x y : BitVec 64) (P : Assertion) (p : Prop)
    (h : p ∧ e ⊨ a ↦[64] x ^^^ y ⋆ P ∧ P ⋆ P = P) : e ⊨ P ⋆ a ↦[64] x ^^^ y := by
  sep_exact h.2.1

/-- Two parts of a separating conjunction do not overlap. -/
example (e : MemEnv) (a : BitVec 64) (x y : BitVec 8) (R : Assertion) :
    ¬ (e ⊨ (a ↦[8] x) ⋆ (a ↦[8] y) ⋆ R) := by
  rintro ⟨-, _, ⟨_, _, d, -, rfl, _, _, d', rfl, rfl, -⟩, -⟩
  have h : (a - a).toNat < 1 := by simp
  rcases d a with h' | h'
  · rw [Heap.range_of_lt h] at h'
    contradiction
  · rw [Heap.union_of_some (Heap.range_of_lt h)] at h'
    contradiction
