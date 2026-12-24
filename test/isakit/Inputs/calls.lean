import Isakit
import Copy
import CopyWord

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

namespace Copy

/-! The effects of the instructions that compute flags or branches. -/

theorem cbz (s : State) (e : MemEnv)
    (h : (s.PC + 20#64).extractLsb' 55 9 = 0#9) :
    wb40000a2 s e 0xb40000a2#32 =
      ⟨.Retired, { s with
        PC := if s.R 2#5 == 0#64 then s.PC + 20#64 else s.PC,
        Branchtypetaken :=
          if s.R 2#5 == 0#64 then .BranchType_DIR else s.Branchtypetaken }, e⟩ := by
  unfold wb40000a2
  simp only [Result.mk.injEq, State.mk.injEq, true_and, and_true]
  bv_decide

theorem subs (s : State) (e : MemEnv) :
    wf1000442 s e 0xf1000442#32 =
      ⟨.Retired, { s with
        PSTATE.C := 1#64 ≤ s.R 2#5, PSTATE.N := (s.R 2#5 - 1#64).msb,
        PSTATE.V := s.R 2#5 == 0x8000000000000000#64,
        PSTATE.Z := s.R 2#5 - 1#64 == 0#64,
        R := update s.R 2#5 (s.R 2#5 - 1#64) }, e⟩ := by
  have h : ∀ a b : BitVec 64, a = b → update s.R 2#5 a = update s.R 2#5 b :=
    fun _ _ h => by rw [h]
  unfold wf1000442
  simp only [Result.mk.injEq, State.mk.injEq, S_PSTATE.mk.injEq, true_and, and_true]
  refine ⟨h _ _ ?_, ?_, ?_, ?_, ?_⟩ <;> bv_decide

theorem bne (s : State) (e : MemEnv)
    (h : (s.PC - 12#64).extractLsb' 55 9 = 0#9) :
    w54ffffa1 s e 0x54ffffa1#32 =
      ⟨.Retired, { s with
        PC := if s.PSTATE.Z then s.PC else s.PC - 12#64,
        Branchtypetaken :=
          if s.PSTATE.Z then s.Branchtypetaken else .BranchType_DIR }, e⟩ := by
  unfold w54ffffa1
  simp only [Result.mk.injEq, State.mk.injEq, true_and, and_true]
  bv_decide

theorem ret (s : State) (e : MemEnv) (h : (s.R 30#5).extractLsb' 55 9 = 0#9) :
    wd65f03c0 s e 0xd65f03c0#32 =
      ⟨.Retired, { s with
        BTypeNext := 0#2, Branchtypetaken := .BranchType_RET, PC := s.R 30#5 }, e⟩ := by
  unfold wd65f03c0
  simp only [Result.mk.injEq, State.mk.injEq, true_and, and_true]
  bv_decide

theorem low_byte (b : BitVec 8) : BitVec.extractLsb' 0 8 (0#56 ++ b) = b := by
  bv_decide

/-- An iteration copies a byte, and leaves the loop after the last one. -/
theorem iteration {base : BitVec 64} (h_base : base < 0x7fffffffff0000#64)
    {s : State} {e : MemEnv} {b d : BitVec 8} {R : Assertion} {writable : Bool}
    (h_pc : s.PC = base + 4#64)
    (h : e ⊨ pointsTo (s.R 1#5) 8 b writable ⋆ (s.R 0#5 ↦[8] d) ⋆ R) :
    Reaches (code base) (fun y =>
      y.1.PC = (if s.R 2#5 - 1#64 = 0#64 then base + 20#64 else base + 4#64) ∧
      y.1.R 0#5 = s.R 0#5 + 1#64 ∧ y.1.R 1#5 = s.R 1#5 + 1#64 ∧
      y.1.R 2#5 = s.R 2#5 - 1#64 ∧ Same s y.1 ∧
      (y.2 ⊨ pointsTo (s.R 1#5) 8 b writable ⋆ (s.R 0#5 ↦[8] b) ⋆ R)) (s, e) := by
  have h_target : (base + 4#64).extractLsb' 55 9 = 0#9 := by bv_decide
  obtain ⟨h_read, h_loaded⟩ := h.load
  have h_dst : e ⊨ (s.R 0#5 ↦[8] d) ⋆ pointsTo (s.R 1#5) 8 b writable ⋆ R := by sep_exact h
  refine code_run (n := 4) (by
    simp only [run, stepi, stepAdvance, isakit_exec, h_pc, w38401423, w38001403,
      subs, bne, h_read, h_loaded, h_target, low_byte]
    rfl) ?_
  refine .done ⟨rfl, rfl, rfl, rfl, ⟨fun i hi => ?_, rfl, rfl, rfl⟩, ?_⟩
  · simp only [List.mem_cons, List.not_mem_nil, or_false, not_or] at hi
    simp [hi]
  · sep_exact h_dst.store b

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
    rw [← h2, h_count₁] at h_pc₁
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
    refine code_run (n := 1) (by
      simp only [run, stepi, stepAdvance, isakit_exec, h_pc', ret, h_lr, h_canonical]
      rfl) ?_
    exact .done ⟨rfl, Same.preserved ⟨h_same.R, h_same.SP, h_same.Z, h_same.control⟩, by sep_exact h'⟩
  by_cases h_empty : l = []
  · subst h_empty
    obtain rfl := List.length_eq_zero_iff.mp h_old
    have h2 : s.R 2#5 = 0#64 := h_count
    refine code_run (n := 1) (by
      simp only [run, stepi, stepAdvance, isakit_exec, h_pc, cbz, h_target, h2]
      rfl) ?_
    exact finish _ _ rfl ⟨fun _ _ => rfl, rfl, rfl, rfl⟩ (by sep_exact h)
  · have h2 : ¬ s.R 2#5 = 0#64 := by
      have := List.length_pos_iff.mpr h_empty
      rw [h_count]
      bv_omega
    refine code_run (n := 1) (by
      simp only [run, stepi, stepAdvance, isakit_exec, h_pc, cbz, h_target, h2]
      rfl) ?_
    refine Reaches.seq (loop h_base writable l old _ _ (owned (s.SP_EL0 - 0#64) 0 ⋆ R) h_empty
      h_old h_len rfl h_count (by sep_exact h)) ?_
    rintro ⟨s₁, e₁⟩ ⟨h_pc₁, h_same, h₁⟩
    exact finish s₁ e₁ h_pc₁ ⟨h_same.R, h_same.SP, h_same.Z, h_same.control⟩ (by sep_exact h₁)

end Copy

namespace CopyWord

/-! The stack accesses, when SP is aligned to 16 bytes and memory accesses are
little-endian, as bit 24 of SCTLR_EL1 decides. -/

theorem stp (s : State) (e : MemEnv) (h : s.SP_EL0.extractLsb' 0 4 = 0#4)
    (h_little : s.SCTLR_EL1.getLsbD 24 = false) :
    wa9bf7bfd s e 0xa9bf7bfd#32 =
      ⟨.Retired, { s with SP_EL0 := s.SP_EL0 - 16#64 },
        e.stored (s.SP_EL0 - 16#64) 128 (s.R 30#5 ++ s.R 29#5)⟩ := by
  have h' : (s.SP_EL0 != s.SP_EL0 - (0#60 ++ s.SP_EL0.extractLsb' 0 4)) = false := by
    rw [h]; bv_decide
  cases hs : s.SCTLR_EL1.getLsbD 4 <;>
    simp only [wa9bf7bfd, isakit_exec, h', hs, h_little] <;> rfl

theorem ldp {s : State} {e : MemEnv} {x y : BitVec 64}
    (h : s.SP_EL0.extractLsb' 0 4 = 0#4)
    (h_little : s.SCTLR_EL1.getLsbD 24 = false)
    (h_read : e.mem.read s.SP_EL0 128 = y ++ x) :
    wa8c17bfd s e 0xa8c17bfd#32 =
      ⟨.Retired, { s with SP_EL0 := s.SP_EL0 + 16#64,
                          R := update (update s.R 29#5 x) 30#5 y },
        e.loaded s.SP_EL0 128⟩ := by
  have h' : (s.SP_EL0 != s.SP_EL0 - (0#60 ++ s.SP_EL0.extractLsb' 0 4)) = false := by
    rw [h]; bv_decide
  have low : BitVec.extractLsb' 0 64 (y ++ x) = x := by bv_decide
  have high : BitVec.extractLsb' 64 64 (y ++ x) = y := by bv_decide
  cases hs : s.SCTLR_EL1.getLsbD 4 <;>
    simp only [wa8c17bfd, isakit_exec, h', hs, h_little, h_read, low, high] <;> rfl

theorem bl (s : State) (e : MemEnv) (h : (s.PC - 32#64).extractLsb' 55 9 = 0#9) :
    w97fffff8 s e 0x97fffff8#32 =
      ⟨.Retired, { s with
        Branchtypetaken := .BranchType_DIRCALL, PC := s.PC - 32#64,
        R := update s.R 30#5 (s.PC + 4#64) }, e⟩ := by
  unfold w97fffff8
  simp only [Result.mk.injEq, State.mk.injEq, true_and, and_true]
  bv_decide

theorem ret (s : State) (e : MemEnv) (h : (s.R 30#5).extractLsb' 55 9 = 0#9) :
    wd65f03c0 s e 0xd65f03c0#32 =
      ⟨.Retired, { s with
        BTypeNext := 0#2, Branchtypetaken := .BranchType_RET, PC := s.R 30#5 }, e⟩ := by
  unfold wd65f03c0
  simp only [Result.mk.injEq, State.mk.injEq, true_and, and_true]
  bv_decide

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
        bytes dst old ⋆ R)) (.contains h_code ?_) ?_
  · refine code_run (n := 3) (by
      simp only [run, stepi, stepAdvance, isakit_exec, h_pc, stp, h_aligned, h_little,
        wd2800102, bl, h_target]
      rfl) ?_
    exact .done ⟨rfl, rfl, rfl, rfl, rfl, by rw [← h_link]; exact h.store _⟩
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
  obtain ⟨h_read, h_loaded⟩ := h₃.load
  have h_aligned₂ : (s.SP_EL0 - 16#64).extractLsb' 0 4 = 0#4 := by bv_decide
  refine .contains h_code (code_run (n := 2) (by
    simp only [run, stepi, stepAdvance, isakit_exec, h_pc₂, h_SP₂, ldp (x := s.R 29#5)
      (y := r), h_aligned₂, h_little₂, h_read, h_loaded, ret, h_canonical]
    rfl) ?_)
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

#print axioms CopyWord.program_spec
