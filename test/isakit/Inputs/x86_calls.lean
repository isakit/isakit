import Isakit
import Increment
import Twice

/-!
Proofs with the program logic about two functions that follow the System V
calling convention, with models of their own. The proof of `increment_twice`
uses the specification of `increment`, which it calls twice.
-/

open Isakit Isakit.X86 UserState

/-- The bits by which the specification tests that the first and the last byte
of an access of 8 bytes have canonical addresses. -/
theorem canonical {a : BitVec 64} (h : User a 8) :
    a.getLsbD 47 = false ∧ a.extractLsb' 48 16 = 0#16 ∧
      (a + 7#64).getLsbD 47 = false ∧ (a + 7#64).extractLsb' 48 16 = 0#16 :=
  have h₁ := h.canonical (by decide)
  have h₂ := (h.part (b := a + 7#64) (k := 1) (by bv_omega)).canonical (by decide)
  ⟨h₁.1, h₁.2, h₂.1, h₂.2⟩

/-- Runs one instruction of a program and proves its effect on the registers. No
instruction of the programs changes a control register. -/
macro "effect" "[" hs:Lean.Parser.Tactic.simpLemma,* "]" : tactic => `(tactic| (
  simp only [isakit_exec, $hs,*]
  refine ⟨_, _, rfl, ?_, rfl, ⟨⟨rfl, rfl⟩, ?_, ?_, ?_⟩, rfl⟩ <;>
    first
      | rfl
      | (simp only [isakit_exec]; bv_decide)
      | (refine congrArg (update _ _) ?_; bv_decide)))

namespace Increment

/-- The first instruction, whose sum is in RAX. -/
theorem lea {base : BitVec 64} {s : State} (e : MemEnv) (h_pc : s.RIP = base)
    (h : Running s) :
    ∃ s' p, run base 1 s e = ⟨.Retired, s', e, p⟩ ∧
      s'.GPR = update s.GPR 0#5 (s.GPR 7#5 + 1#64) ∧ s'.RIP = base + 4#64 ∧
      Running s' ∧ Registers.control s' = Registers.control s := by
  obtain ⟨⟨r₁, r₂⟩, h_tf, h_df, h_ac⟩ := h
  simp only [isakit_exec] at h_tf h_df h_ac
  effect [run, stepi, stepAdvance, h_pc, x488d4701, h_tf, r₁, r₂]

theorem ret {base r : BitVec 64} {s : State} {e : MemEnv} {R : Assertion}
    (h_pc : s.RIP = base + 4#64) (h : Running s)
    (h_mem : e ⊨ (s.GPR 4#5 ↦[64] r) ⋆ R) (h_sp : User (s.GPR 4#5) 8)
    (h_r : User r 1) :
    ∃ s' p, run base 1 s e = ⟨.Retired, s', e, p⟩ ∧
      s'.GPR = update s.GPR 4#5 (s.GPR 4#5 + 8#64) ∧ s'.RIP = r ∧ Running s' ∧
      Registers.control s' = Registers.control s := by
  obtain ⟨⟨r₁, r₂⟩, h_tf, h_df, h_ac⟩ := h
  simp only [isakit_exec] at h_tf h_df h_ac
  obtain ⟨h_read, h_loaded⟩ := h_mem.load
  obtain ⟨a₁, a₂, a₃, a₄⟩ := canonical h_sp
  obtain ⟨b₁, b₂⟩ := h_r.canonical (by decide)
  effect [run, stepi, stepAdvance, h_pc, xc3, h_tf, h_ac, r₁, r₂, h_read, h_loaded,
    a₁, a₂, a₃, a₄, b₁, b₂]

/-- `increment` returns its argument plus one. -/
theorem increment_spec (base n : BitVec 64) :
    Function (code base) base 0 (fun s => .pure (s.GPR 7#5 = n))
      (fun _ s' => .pure (s'.GPR 0#5 = n + 1#64)) := by
  intro r R s e h_pc h_entry h
  rw [MemEnv.Satisfies.pure_iff] at h
  obtain ⟨h_n, h⟩ := h
  simp only [isakit_exec] at h_pc h
  have h_user := h_entry.user
  simp only [isakit_exec, BitVec.sub_zero, Nat.zero_add] at h_user
  obtain ⟨s₁, p₁, h₁, h_gpr₁, h_pc₁, h_run₁, h_ctl₁⟩ := lea e h_pc h_entry.running
  have h_sp : s₁.GPR 4#5 = s.GPR 4#5 := by simp [h_gpr₁]
  obtain ⟨s₂, p₂, h₂, h_gpr₂, h_pc₂, h_run₂, h_ctl₂⟩ := ret h_pc₁ h_run₁
    (h_sp ▸ h) (h_sp ▸ h_user) h_entry.canonical
  refine code_run h₁ (code_run h₂ (.done ⟨h_pc₂, h_run₂, ?_,
    ⟨?_, ?_, ?_, h_ctl₂.trans h_ctl₁⟩, ?_⟩))
  · simp [isakit_exec, h_gpr₂, h_sp]
  · simp [isakit_exec, h_gpr₂, h_gpr₁]
  · simp [isakit_exec, h_gpr₂, h_gpr₁]
  · intro i a b
    have h4 : i ≠ 4#5 := by bv_omega
    have h0 : i ≠ 0#5 := by bv_omega
    simp [isakit_exec, h_gpr₂, h_gpr₁, h4, h0]
  · rw [MemEnv.Satisfies.pure_iff]
    exact ⟨by simp [h_gpr₂, h_gpr₁, h_n], h.to_owned⟩

end Increment

namespace Twice

theorem sub {base : BitVec 64} {s : State} (e : MemEnv) (h_pc : s.RIP = base)
    (h : Running s) :
    ∃ s' p, run base 1 s e = ⟨.Retired, s', e, p⟩ ∧
      s'.GPR = update s.GPR 4#5 (s.GPR 4#5 - 8#64) ∧ s'.RIP = base + 4#64 ∧
      Running s' ∧ Registers.control s' = Registers.control s := by
  obtain ⟨⟨r₁, r₂⟩, h_tf, h_df, h_ac⟩ := h
  simp only [isakit_exec] at h_tf h_df h_ac
  effect [run, stepi, stepAdvance, h_pc, x4883ec08, h_tf, r₁, r₂]

theorem mov {base : BitVec 64} {s : State} (e : MemEnv)
    (h_pc : s.RIP = base + 9#64) (h : Running s) :
    ∃ s' p, run base 1 s e = ⟨.Retired, s', e, p⟩ ∧
      s'.GPR = update s.GPR 7#5 (s.GPR 0#5) ∧ s'.RIP = base + 12#64 ∧
      Running s' ∧ Registers.control s' = Registers.control s := by
  obtain ⟨⟨r₁, r₂⟩, h_tf, h_df, h_ac⟩ := h
  simp only [isakit_exec] at h_tf h_df h_ac
  effect [run, stepi, stepAdvance, h_pc, x4889c7, h_tf, r₁, r₂]

theorem add {base : BitVec 64} {s : State} (e : MemEnv)
    (h_pc : s.RIP = base + 17#64) (h : Running s) :
    ∃ s' p, run base 1 s e = ⟨.Retired, s', e, p⟩ ∧
      s'.GPR = update s.GPR 4#5 (s.GPR 4#5 + 8#64) ∧ s'.RIP = base + 21#64 ∧
      Running s' ∧ Registers.control s' = Registers.control s := by
  obtain ⟨⟨r₁, r₂⟩, h_tf, h_df, h_ac⟩ := h
  simp only [isakit_exec] at h_tf h_df h_ac
  effect [run, stepi, stepAdvance, h_pc, x4883c408, h_tf, r₁, r₂]

theorem ret {base r : BitVec 64} {s : State} {e : MemEnv} {R : Assertion}
    (h_pc : s.RIP = base + 21#64) (h : Running s)
    (h_mem : e ⊨ (s.GPR 4#5 ↦[64] r) ⋆ R) (h_sp : User (s.GPR 4#5) 8)
    (h_r : User r 1) :
    ∃ s' p, run base 1 s e = ⟨.Retired, s', e, p⟩ ∧
      s'.GPR = update s.GPR 4#5 (s.GPR 4#5 + 8#64) ∧ s'.RIP = r ∧ Running s' ∧
      Registers.control s' = Registers.control s := by
  obtain ⟨⟨r₁, r₂⟩, h_tf, h_df, h_ac⟩ := h
  simp only [isakit_exec] at h_tf h_df h_ac
  obtain ⟨h_read, h_loaded⟩ := h_mem.load
  obtain ⟨a₁, a₂, a₃, a₄⟩ := canonical h_sp
  obtain ⟨b₁, b₂⟩ := h_r.canonical (by decide)
  effect [run, stepi, stepAdvance, h_pc, xc3, h_tf, h_ac, r₁, r₂, h_read, h_loaded,
    a₁, a₂, a₃, a₄, b₁, b₂]

/-- The two calls, at offsets 4 and 12, push the address after them. -/
theorem call {base o : BitVec 64} (h_o : o = 4#64 ∨ o = 12#64) {s : State}
    (e : MemEnv) (h_pc : s.RIP = base + o) (h : Running s)
    (h_sp : User (s.GPR 4#5 - 8#64) 8) (h_target : User (base - 5#64) 1) :
    ∃ s' p, run base 1 s e =
        ⟨.Retired, s', e.stored (s.GPR 4#5 - 8#64) 64 (base + (o + 5#64)), p⟩ ∧
      s'.GPR = update s.GPR 4#5 (s.GPR 4#5 - 8#64) ∧ s'.RIP = base - 5#64 ∧
      Running s' ∧ Registers.control s' = Registers.control s := by
  obtain ⟨⟨r₁, r₂⟩, h_tf, h_df, h_ac⟩ := h
  simp only [isakit_exec] at h_tf h_df h_ac
  obtain ⟨a₁, a₂, a₃, a₄⟩ := canonical h_sp
  obtain ⟨b₁, b₂⟩ := h_target.canonical (by decide)
  have h_last : s.GPR 4#5 - 8#64 + 7#64 = s.GPR 4#5 - 1#64 := by bv_omega
  rw [h_last] at a₃ a₄
  rcases h_o with rfl | rfl <;>
    effect [run, stepi, stepAdvance, h_pc, xe8f2ffffff, xe8eaffffff, h_tf, h_ac, r₁,
      r₂, a₁, a₂, a₃, a₄, b₁, b₂]

/-- What `increment_twice` keeps between its calls, `n` being the argument of
the next instruction or the last result. -/
structure Frame (s₀ s : State) : Prop where
  running : Running s
  sp : s.GPR 4#5 = s₀.GPR 4#5 - 8#64
  kept : Preserved s₀ s

/-- A call of `increment` from either call instruction. -/
theorem call_increment {c : Code State} {base : BitVec 64}
    (h_code : c.Contains (code base))
    (h_inc : c.Contains (Increment.code (base - 5#64))) {o : BitVec 64}
    (h_o : o = 4#64 ∨ o = 12#64) (h_low : 5#64 ≤ base) (h_base : User base 22)
    {s₀ s : State} {e : MemEnv} {R : Assertion} (h_pc : s.RIP = base + o)
    (h : Frame s₀ s) (h_sp : User (s₀.GPR 4#5 - 16#64) 24)
    (h_aligned : (s₀.GPR 4#5).extractLsb' 0 4 = 8#4)
    (h_mem : e ⊨ owned (s₀.GPR 4#5 - 16#64) 8 ⋆ R) :
    Reaches c (fun y => y.1.RIP = base + (o + 5#64) ∧ Frame s₀ y.1 ∧
      y.1.GPR 0#5 = s.GPR 7#5 + 1#64 ∧ (y.2 ⊨ owned (s₀.GPR 4#5 - 16#64) 8 ⋆ R))
      (s, e) := by
  have h_slot : s.GPR 4#5 - 8#64 = s₀.GPR 4#5 - 16#64 := by rw [h.sp]; bv_omega
  obtain ⟨v, h_mem⟩ := MemEnv.Satisfies.of_owned (w := 64) h_mem (by decide) (by decide)
  obtain ⟨s₁, p₁, h₁, h_gpr₁, h_pc₁, h_run₁, h_ctl₁⟩ := call h_o e h_pc h.running
    (h_slot ▸ h_sp.part (by bv_omega)) (by simp only [User] at *; bv_omega)
  rw [h_slot] at h₁ h_gpr₁
  have h_sp₁ : s₁.GPR 4#5 = s₀.GPR 4#5 - 16#64 := by simp [h_gpr₁]
  refine Reaches.seq (.contains h_code (code_run h₁ (.done (post := (· = (s₁, _))) rfl))) ?_
  rintro _ rfl
  refine Reaches.weaken ((Increment.increment_spec (base - 5#64) (s.GPR 7#5)).contains
    h_inc (base + (o + 5#64)) R s₁ _ h_pc₁
    ⟨h_run₁, by simp only [isakit_exec, h_sp₁]; bv_decide,
      by simp only [isakit_exec, h_sp₁, BitVec.sub_zero]; exact h_sp.part (by bv_omega),
      by simp only [User] at *; rcases h_o with rfl | rfl <;> bv_omega⟩ ?_) ?_
  · rw [MemEnv.Satisfies.pure_iff, owned_zero, Assertion.emp_sep]
    simp only [isakit_exec, h_sp₁]
    exact ⟨by simp [h_gpr₁], h_mem.store _⟩
  rintro ⟨s₂, e₂⟩ ⟨h_pc₂, h_run₂, h_sp₂, h_kept₂, h₂⟩
  rw [MemEnv.Satisfies.pure_iff, owned_zero, Assertion.emp_sep] at h₂
  simp only [isakit_exec, h_sp₁] at h_pc₂ h_sp₂ h₂
  have h_kept₁ : Preserved s s₁ := by
    refine ⟨by simp [isakit_exec, h_gpr₁], by simp [isakit_exec, h_gpr₁], ?_, h_ctl₁⟩
    intro i a b
    have h4 : i ≠ 4#5 := by bv_omega
    simp [isakit_exec, h_gpr₁, h4]
  exact ⟨h_pc₂, ⟨h_run₂, by rw [h_sp₂], (h.kept.trans h_kept₁).trans h_kept₂⟩,
    h₂.1, h₂.2⟩

/-- `increment_twice` returns its argument plus two, in any code that contains
both functions. -/
theorem increment_twice_spec {c : Code State} {base : BitVec 64}
    (h_code : c.Contains (code base))
    (h_inc : c.Contains (Increment.code (base - 5#64))) (h_low : 5#64 ≤ base)
    (h_base : User base 22) (n : BitVec 64) :
    Function c base 16 (fun s => .pure (s.GPR 7#5 = n))
      (fun _ s' => .pure (s'.GPR 0#5 = n + 2#64)) := by
  intro r R s e h_pc h_entry h
  rw [MemEnv.Satisfies.pure_iff] at h
  obtain ⟨h_n, h⟩ := h
  have h_user := h_entry.user
  have h_aligned := h_entry.aligned
  simp only [isakit_exec] at h_pc h h_user h_aligned
  have h_split : owned (s.GPR 4#5 - 16#64) 16 =
      (owned (s.GPR 4#5 - 16#64) 8 ⋆ owned (s.GPR 4#5 - 8#64) 8) := by
    rw [show s.GPR 4#5 - 8#64 = s.GPR 4#5 - 16#64 + 8#64 by bv_omega]
    exact owned_add _ 8 8 (by decide)
  rw [h_split] at h
  obtain ⟨s₁, p₁, h₁, h_gpr₁, h_pc₁, h_run₁, h_ctl₁⟩ := sub e h_pc h_entry.running
  refine Reaches.seq (.contains h_code (code_run h₁ (.done (post := (· = (s₁, _))) rfl))) ?_
  rintro _ rfl
  have f₁ : Frame s s₁ := ⟨h_run₁, by simp [h_gpr₁], by simp [isakit_exec, h_gpr₁],
    by simp [isakit_exec, h_gpr₁], fun i a b => by
      have h4 : i ≠ 4#5 := by bv_omega
      simp [isakit_exec, h_gpr₁, h4], h_ctl₁⟩
  refine Reaches.seq (call_increment h_code h_inc (.inl rfl) h_low h_base h_pc₁ f₁ h_user
    h_aligned (R := (s.GPR 4#5 ↦[64] r) ⋆ owned (s.GPR 4#5 - 8#64) 8 ⋆ R)
    (by sep_exact h)) ?_
  rintro ⟨s₂, e₂⟩ ⟨h_pc₂, f₂, h_rax₂, h₂⟩
  dsimp only at h_pc₂ f₂ h_rax₂ h₂
  obtain ⟨s₃, p₃, h₃, h_gpr₃, h_pc₃, h_run₃, h_ctl₃⟩ := mov e₂ h_pc₂ f₂.running
  refine Reaches.seq (.contains h_code (code_run h₃ (.done (post := (· = (s₃, _))) rfl))) ?_
  rintro _ rfl
  have f₃ : Frame s s₃ := ⟨h_run₃, by simp [h_gpr₃, f₂.sp],
    f₂.kept.trans ⟨by simp [isakit_exec, h_gpr₃], by simp [isakit_exec, h_gpr₃],
      fun i a b => by
        have h7 : i ≠ 7#5 := by bv_omega
        simp [isakit_exec, h_gpr₃, h7], h_ctl₃⟩⟩
  refine Reaches.seq (call_increment h_code h_inc (.inr rfl) h_low h_base h_pc₃ f₃ h_user
    h_aligned h₂) ?_
  rintro ⟨s₄, e₄⟩ ⟨h_pc₄, f₄, h_rax₄, h₄⟩
  dsimp only at h_pc₄ f₄ h_rax₄ h₄
  obtain ⟨s₅, p₅, h₅, h_gpr₅, h_pc₅, h_run₅, h_ctl₅⟩ := add e₄ h_pc₄ f₄.running
  have h_sp₅ : s₅.GPR 4#5 = s.GPR 4#5 := by
    simp only [h_gpr₅, update_same, f₄.sp, BitVec.sub_add_cancel]
  have h_mem : e₄ ⊨ (s.GPR 4#5 ↦[64] r) ⋆ owned (s.GPR 4#5 - 16#64) 8 ⋆
      owned (s.GPR 4#5 - 8#64) 8 ⋆ R := by sep_exact h₄
  obtain ⟨s₆, p₆, h₆, h_gpr₆, h_pc₆, h_run₆, h_ctl₆⟩ := ret h_pc₅ h_run₅ (h_sp₅ ▸ h_mem)
    (h_sp₅ ▸ h_user.part (by bv_omega)) h_entry.canonical
  refine .contains h_code (code_run h₅ (code_run h₆ (.done ⟨h_pc₆, h_run₆, ?_,
    f₄.kept.trans ⟨?_, ?_, ?_, h_ctl₆.trans h_ctl₅⟩, ?_⟩)))
  · simp [isakit_exec, h_gpr₆, h_sp₅]
  · simp [isakit_exec, h_gpr₆, h_gpr₅]
  · simp [isakit_exec, h_gpr₆, h_gpr₅]
  · intro i a b
    have h4 : i ≠ 4#5 := by bv_omega
    simp [isakit_exec, h_gpr₆, h_gpr₅, h4]
  · rw [MemEnv.Satisfies.pure_iff]
    refine ⟨?_, ?_⟩
    · simp only [h_gpr₆, h_gpr₅, h_rax₄, h_gpr₃, h_rax₂, h_gpr₁, h_n, isakit_exec]
    · simp only [isakit_exec]
      rw [h_split]
      sep_exact h_mem.to_owned

/-- The program that holds both functions. -/
theorem program_spec {base : BitVec 64} (h_low : 5#64 ≤ base) (h_base : User base 22)
    (n : BitVec 64) :
    Function ((code base).union (Increment.code (base - 5#64))) base 16
      (fun s => .pure (s.GPR 7#5 = n)) (fun _ s' => .pure (s'.GPR 0#5 = n + 2#64)) := by
  refine increment_twice_spec (Code.union_contains_left _ _)
    (Code.union_contains_right fun x => ?_) h_low h_base n
  by_cases h : x.1.RIP - base < 22#64
  · exact .inr (Increment.code_none (by bv_omega))
  · exact .inl (code_none (by bv_omega))

end Twice

#print axioms Twice.program_spec
