import Isakit.MemEnv

/-!
Total correctness of machine code. Code is a partial function that runs one
instruction from a state and an environment, and `Reaches` holds when it runs
to a state that satisfies a postcondition. The specification of a function is
stated for every code that contains the function, so that the specifications of
functions with models of their own compose where one calls another.
-/

namespace Isakit

/-- Runs one instruction, or fails when no instruction retires. -/
abbrev Code (σ : Type) := σ × MemEnv → Option (σ × MemEnv)

namespace Code

variable {σ : Type}

/-- `c` runs every instruction that `f` runs, in the same way. -/
def Contains (c f : Code σ) : Prop :=
  ∀ x y, f x = some y → c x = some y

/-- The code of `f`, and of `g` where `f` has no instruction. -/
def union (f g : Code σ) : Code σ := fun x => (f x).or (g x)

theorem Contains.refl (c : Code σ) : c.Contains c := fun _ _ h => h

theorem Contains.trans {c f g : Code σ} (h : c.Contains f) (h' : f.Contains g) :
    c.Contains g := fun x y hg => h x y (h' x y hg)

theorem union_contains_left (f g : Code σ) : (f.union g).Contains f := by
  intro x y h
  simp only [union, h, Option.some_or]

/-- Codes whose instructions are at different addresses are both contained in
their union. -/
theorem union_contains_right {f g : Code σ} (h : ∀ x, f x = none ∨ g x = none) :
    (f.union g).Contains g := by
  intro x y hg
  rcases h x with hf | hg'
  · simp only [union, hf, Option.none_or, hg]
  · rw [hg] at hg'
    contradiction

theorem union_eq_none {f g : Code σ} {x : σ × MemEnv} :
    f.union g x = none ↔ f x = none ∧ g x = none := by
  simp only [union, Option.or_eq_none_iff]

end Code

/-- `c` runs from `x` to a state and an environment that satisfy `post`. -/
inductive Reaches {σ : Type} (c : Code σ) (post : σ × MemEnv → Prop) :
    σ × MemEnv → Prop
  | done {x : σ × MemEnv} (h : post x) : Reaches c post x
  | step {x y : σ × MemEnv} (h : c x = some y) (h' : Reaches c post y) :
    Reaches c post x

namespace Reaches

variable {σ : Type} {c : Code σ} {post mid : σ × MemEnv → Prop}
  {x : σ × MemEnv}

/-- Composes two runs, the second from every state in which the first ends. -/
theorem seq (h : Reaches c mid x) (h' : ∀ y, mid y → Reaches c post y) :
    Reaches c post x := by
  induction h with
  | done hm => exact h' _ hm
  | step hs _ ih => exact .step hs ih

theorem weaken (h : Reaches c mid x) (h' : ∀ y, mid y → post y) :
    Reaches c post x :=
  h.seq fun y hy => .done (h' y hy)

/-- A run of a part of the code is a run of the code. -/
theorem contains {f : Code σ} (hc : c.Contains f) (h : Reaches f post x) :
    Reaches c post x := by
  induction h with
  | done h => exact .done h
  | step hs _ ih => exact .step (hc _ _ hs) ih

/-- Proves a loop from an invariant over a ghost value `g`. The body runs from a
state in which the invariant holds of `g` to the postcondition, or to one in
which it holds of a smaller value. -/
theorem loop {γ : Type} {lt : γ → γ → Prop} (wf : WellFounded lt)
    (inv : γ → σ × MemEnv → Prop) (g : γ) (h : inv g x)
    (body : ∀ g y, inv g y →
      Reaches c (fun z => post z ∨ ∃ g', lt g' g ∧ inv g' z) y) :
    Reaches c post x := by
  induction g using wf.induction generalizing x with
  | h g ih =>
    refine (body g x h).seq fun z hz => ?_
    rcases hz with hz | ⟨g', hlt, hz⟩
    · exact .done hz
    · exact ih g' hlt hz

/-- `loop` for an invariant over a natural number that counts down. -/
theorem countdown (inv : Nat → σ × MemEnv → Prop) (n : Nat) (h : inv n x)
    (body : ∀ n y, inv n y →
      Reaches c (fun z => post z ∨ ∃ k, k < n ∧ inv k z) y) :
    Reaches c post x :=
  loop Nat.lt_wfRel.wf inv n h body

end Reaches

end Isakit
