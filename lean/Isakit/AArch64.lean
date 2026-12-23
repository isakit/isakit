import Isakit.Reaches
import Isakit.Sep

/-!
Functions that follow the Procedure Call Standard for the Arm 64-bit
Architecture (AAPCS64), in user mode. The definitions do not cover arguments and
results on the stack, the registers of SVE and SME, and the rule that memory below
SP is not used.
-/

namespace Isakit.AArch64

/-- The registers of a state that calls use. A model whose state holds them has
an instance. -/
class Registers (σ : Type) where
  x : σ → BitVec 5 → BitVec 64
  sp : σ → BitVec 64
  pc : σ → BitVec 64
  v : σ → BitVec 5 → BitVec 128
  /-- The control registers, as the state with default values in place of the
  other registers of the class, the condition flags, FPSR, and the state that
  every branch changes. -/
  control : σ → σ

open Registers

variable {σ : Type} [Registers σ]

/-- What a function assumes of the registers when it is called to return to
`ret`. The top nine bits of `ret` are clear, so that the processor returns to it
with or without address tags. -/
structure Entry (s : σ) (ret : BitVec 64) : Prop where
  link : x s 30#5 = ret
  aligned : (sp s).extractLsb' 0 4 = 0#4
  canonical : ret.extractLsb' 55 9 = 0#9

/-- `s'` has the values that a call from `s` preserves, which are SP, X19 to
X29, the low halves of V8 to V15, and the control registers. -/
structure Preserved (s s' : σ) : Prop where
  sp : sp s' = sp s
  x : ∀ i, 19#5 ≤ i → i ≤ 29#5 → x s' i = x s i
  v : ∀ i, 8#5 ≤ i → i ≤ 15#5 →
    (v s' i).extractLsb' 0 64 = (v s i).extractLsb' 0 64
  control : control s' = control s

theorem Preserved.refl (s : σ) : Preserved s s :=
  ⟨rfl, fun _ _ _ => rfl, fun _ _ _ => rfl, rfl⟩

theorem Preserved.trans {s s' s'' : σ} (h : Preserved s s') (h' : Preserved s' s'') :
    Preserved s s'' where
  sp := h'.sp.trans h.sp
  x i a b := (h'.x i a b).trans (h.x i a b)
  v i a b := (h'.v i a b).trans (h.v i a b)
  control := h'.control.trans h.control

/-- The code `c` has a function at `entry` that uses at most `stack` bytes below
SP. Called from a state `s` whose memory satisfies `pre s`, it returns in a state
`s'` whose memory satisfies `post s s'`, preserves the registers that calls
preserve, and leaves the memory that `R` describes. -/
def Function (c : Code σ) (entry : BitVec 64) (stack : Nat) (pre : σ → Assertion)
    (post : σ → σ → Assertion) : Prop :=
  ∀ (ret : BitVec 64) (R : Assertion) (s : σ) (e : MemEnv), pc s = entry →
    Entry s ret →
    (e ⊨ pre s ⋆ owned (sp s - BitVec.ofNat 64 stack) stack ⋆ R) →
    Reaches c (fun y => pc y.1 = ret ∧ Preserved s y.1 ∧
      (y.2 ⊨ post s y.1 ⋆ owned (sp s - BitVec.ofNat 64 stack) stack ⋆ R)) (s, e)

/-- A function of a part of the code is a function of the code. -/
theorem Function.contains {c f : Code σ} (hc : c.Contains f) {entry : BitVec 64}
    {stack : Nat} {pre : σ → Assertion} {post : σ → σ → Assertion}
    (h : Function f entry stack pre post) : Function c entry stack pre post :=
  fun ret R s e hp he hm => (h ret R s e hp he hm).contains hc

/-- A function with a weaker precondition, a stronger postcondition, and less
stack is one with the others. The postconditions are compared for states that a
call relates, where the precondition holds at the call. -/
theorem Function.weaken {c : Code σ} {entry : BitVec 64} {n k : Nat}
    {pre pre' : σ → Assertion} {post post' : σ → σ → Assertion}
    (h : Function c entry n pre post) (h_stack : n ≤ k) (h_stack' : k ≤ 2 ^ 64)
    (h_pre : ∀ s h, pre' s h → pre s h)
    (h_post : ∀ s s', (∃ h, pre' s h) → Preserved s s' →
      ∀ h, post s s' h → post' s s' h) :
    Function c entry k pre' post' := by
  intro ret R s e hp he hm
  have hs : ∃ h, pre' s h :=
    let ⟨_, _, ⟨h₁, _, _, _, p, _⟩, _⟩ := hm
    ⟨h₁, p⟩
  rw [stack_split _ h_stack h_stack'] at hm
  refine (h ret (owned (sp s - BitVec.ofNat 64 k) (k - n) ⋆ R) s e hp he ?_).weaken
    fun y ⟨h₁, h₂, h₃⟩ => ⟨h₁, h₂, ?_⟩
  · have hm := hm.mono (Assertion.sep_mono (h_pre s) fun _ => id)
    sep_exact hm
  · have h₃ := h₃.mono (Assertion.sep_mono (h_post s y.1 hs h₂) fun _ => id)
    rw [stack_split _ h_stack h_stack']
    sep_exact h₃

/-- A function leaves memory that its specification does not mention, at
addresses that the state at the call may hold. -/
theorem Function.frame {c : Code σ} {entry : BitVec 64} {stack : Nat}
    {pre : σ → Assertion} {post : σ → σ → Assertion}
    (h : Function c entry stack pre post) (P : σ → Assertion) :
    Function c entry stack (fun s => pre s ⋆ P s)
      fun s s' => post s s' ⋆ P s := by
  intro ret R s e hp he hm
  refine (h ret (P s ⋆ R) s e hp he (by sep_exact hm)).weaken
    fun y ⟨h₁, h₂, h₃⟩ => ⟨h₁, h₂, by sep_exact h₃⟩

end Isakit.AArch64
