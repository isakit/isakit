import Isakit.Reaches
import Isakit.Sep

/-!
Functions that follow the calling convention of the System V Application Binary
Interface for x86-64, in user mode. The definitions do not cover arguments and
results on the stack, and a function that uses the red zone counts it in its
stack.
-/

namespace Isakit.X86

/-- The registers of a state that calls use. A model whose state holds them has
an instance. -/
class Registers (σ : Type) where
  gpr : σ → BitVec 5 → BitVec 64
  rip : σ → BitVec 64
  rflags : σ → BitVec 64
  /-- The processor is between two instructions. -/
  ready : σ → Prop
  /-- The control registers, as the state with default values in place of the
  other registers of the class, the vector and mask registers, the status bits of
  MXCSR, and the state of the instruction in progress. -/
  control : σ → σ

open Registers

variable {σ : Type} [Registers σ]

/-- The `n` bytes at `a` are user memory, whose addresses are canonical. -/
def User (a : BitVec 64) (n : Nat) : Prop := a.toNat + n ≤ 2 ^ 47

theorem User.part {a b : BitVec 64} {n k : Nat} (h : User a n)
    (hk : (b - a).toNat + k ≤ n) : User b k := by
  simp only [User, BitVec.toNat_sub] at h hk ⊢
  have := a.isLt
  have := b.isLt
  omega

/-- The bits by which the specification tests that an address is canonical. -/
theorem User.canonical {a : BitVec 64} {n : Nat} (h : User a n) (hn : 0 < n) :
    a.getLsbD 47 = false ∧ a.extractLsb' 48 16 = 0#16 := by
  have h' : a < 0x800000000000#64 := by
    simp only [User] at h
    simp only [BitVec.lt_def, BitVec.toNat_ofNat]
    omega
  constructor <;> bv_decide

/-- The processor runs user code: it is between two instructions, and the trap,
direction, and alignment check flags are clear. -/
structure Running (s : σ) : Prop where
  ready : ready s
  trap : (rflags s).getLsbD 8 = false
  direction : (rflags s).getLsbD 10 = false
  align : (rflags s).getLsbD 18 = false

/-- What a function assumes of the registers when it is called to return to
`ret` with `stack` bytes below the return address. -/
structure Entry (s : σ) (ret : BitVec 64) (stack : Nat) : Prop where
  running : Running s
  aligned : (gpr s 4#5).extractLsb' 0 4 = 8#4
  user : User (gpr s 4#5 - BitVec.ofNat 64 stack) (stack + 8)
  canonical : User ret 1

/-- `s'` has the values that a call from `s` preserves, which are RBX, RBP, R12
to R15, and the control registers. -/
structure Preserved (s s' : σ) : Prop where
  rbx : gpr s' 3#5 = gpr s 3#5
  rbp : gpr s' 5#5 = gpr s 5#5
  high : ∀ i, 12#5 ≤ i → i ≤ 15#5 → gpr s' i = gpr s i
  control : control s' = control s

theorem Preserved.refl (s : σ) : Preserved s s :=
  ⟨rfl, rfl, fun _ _ _ => rfl, rfl⟩

theorem Preserved.trans {s s' s'' : σ} (h : Preserved s s') (h' : Preserved s' s'') :
    Preserved s s'' where
  rbx := h'.rbx.trans h.rbx
  rbp := h'.rbp.trans h.rbp
  high i a b := (h'.high i a b).trans (h.high i a b)
  control := h'.control.trans h.control

/-- The code `c` has a function at `entry` that uses at most `stack` bytes below
its return address. Called from a state `s` whose memory satisfies `pre s`, it
returns in a state `s'` whose memory satisfies `post s s'`, removes the return
address from the stack, preserves the registers that calls preserve, and leaves
the memory that `R` describes. -/
def Function (c : Code σ) (entry : BitVec 64) (stack : Nat) (pre : σ → Assertion)
    (post : σ → σ → Assertion) : Prop :=
  ∀ (ret : BitVec 64) (R : Assertion) (s : σ) (e : MemEnv), rip s = entry →
    Entry s ret stack →
    (e ⊨ pre s ⋆ (gpr s 4#5 ↦[64] ret) ⋆
      owned (gpr s 4#5 - BitVec.ofNat 64 stack) stack ⋆ R) →
    Reaches c (fun y => rip y.1 = ret ∧ Running y.1 ∧
      gpr y.1 4#5 = gpr s 4#5 + 8#64 ∧ Preserved s y.1 ∧
      (y.2 ⊨ post s y.1 ⋆ owned (gpr s 4#5) 8 ⋆
        owned (gpr s 4#5 - BitVec.ofNat 64 stack) stack ⋆ R)) (s, e)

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
    (h : Function c entry n pre post) (h_stack : n ≤ k) (h_stack' : k + 8 ≤ 2 ^ 64)
    (h_pre : ∀ s h, pre' s h → pre s h)
    (h_post : ∀ s s', (∃ h, pre' s h) → Preserved s s' →
      ∀ h, post s s' h → post' s s' h) :
    Function c entry k pre' post' := by
  intro ret R s e hp he hm
  have hs : ∃ h, pre' s h :=
    let ⟨_, _, ⟨h₁, _, _, _, p, _⟩, _⟩ := hm
    ⟨h₁, p⟩
  rw [stack_split _ h_stack (by omega)] at hm
  have he' : Entry s ret n := ⟨he.running, he.aligned, he.user.part (by
    have := (gpr s 4#5).isLt
    simp only [BitVec.toNat_sub, BitVec.toNat_ofNat]
    omega), he.canonical⟩
  refine (h ret (owned (gpr s 4#5 - BitVec.ofNat 64 k) (k - n) ⋆ R) s e hp he' ?_).weaken
    fun y ⟨h₁, h₂, h₃, h₄, h₅⟩ => ⟨h₁, h₂, h₃, h₄, ?_⟩
  · have hm := hm.mono (Assertion.sep_mono (h_pre s) fun _ => id)
    sep_exact hm
  · have h₅ := h₅.mono (Assertion.sep_mono (h_post s y.1 hs h₄) fun _ => id)
    rw [stack_split _ h_stack (by omega)]
    sep_exact h₅

/-- A function leaves memory that its specification does not mention, at
addresses that the state at the call may hold. -/
theorem Function.frame {c : Code σ} {entry : BitVec 64} {stack : Nat}
    {pre : σ → Assertion} {post : σ → σ → Assertion}
    (h : Function c entry stack pre post) (P : σ → Assertion) :
    Function c entry stack (fun s => pre s ⋆ P s)
      fun s s' => post s s' ⋆ P s := by
  intro ret R s e hp he hm
  refine (h ret (P s ⋆ R) s e hp he (by sep_exact hm)).weaken
    fun y ⟨h₁, h₂, h₃, h₄, h₅⟩ => ⟨h₁, h₂, h₃, h₄, by sep_exact h₅⟩

end Isakit.X86
