import Isakit.Arith

/-!
The status flags of RFLAGS. The specification writes RFLAGS as the concatenation of
its bits, which the effects of instructions state as the register before with other
status flags.
-/

namespace Isakit.X86

/-- The status flags of an x86-64 instruction. -/
structure Flags where
  CF : Bool
  PF : Bool
  AF : Bool
  ZF : Bool
  SF : Bool
  OF : Bool

/-- The register `f` with the status flags `x`. -/
def withFlags (f : BitVec 64) (x : Flags) : BitVec 64 :=
  f.extractLsb' 12 52 ++ BitVec.ofBool x.OF ++ f.extractLsb' 8 3 ++ BitVec.ofBool x.SF ++
    BitVec.ofBool x.ZF ++ f.extractLsb' 5 1 ++ BitVec.ofBool x.AF ++ f.extractLsb' 3 1 ++
    BitVec.ofBool x.PF ++ f.extractLsb' 1 1 ++ BitVec.ofBool x.CF

section
variable (f : BitVec 64) (x y : Flags)

@[isakit_effect] theorem withFlags_CF : (withFlags f x).getLsbD 0 = x.CF := by
  unfold withFlags; bv_decide
@[isakit_effect] theorem withFlags_PF : (withFlags f x).getLsbD 2 = x.PF := by
  unfold withFlags; bv_decide
@[isakit_effect] theorem withFlags_AF : (withFlags f x).getLsbD 4 = x.AF := by
  unfold withFlags; bv_decide
@[isakit_effect] theorem withFlags_ZF : (withFlags f x).getLsbD 6 = x.ZF := by
  unfold withFlags; bv_decide
@[isakit_effect] theorem withFlags_SF : (withFlags f x).getLsbD 7 = x.SF := by
  unfold withFlags; bv_decide
@[isakit_effect] theorem withFlags_OF : (withFlags f x).getLsbD 11 = x.OF := by
  unfold withFlags; bv_decide

/-- A flag that is not a status flag. -/
theorem withFlags_other (i : Nat) (h : [0, 2, 4, 6, 7, 11].contains i = false) :
    (withFlags f x).getLsbD i = f.getLsbD i := by
  simp only [List.contains_eq_mem, List.mem_cons, List.not_mem_nil, or_false,
    decide_eq_false_iff_not, not_or] at h
  by_cases hi : i < 12
  · have : i = 1 ∨ i = 3 ∨ i = 5 ∨ i = 8 ∨ i = 9 ∨ i = 10 := by omega
    rcases this with rfl | rfl | rfl | rfl | rfl | rfl <;> (unfold withFlags; bv_decide)
  · have e : (withFlags f x).extractLsb' 12 52 = f.extractLsb' 12 52 := by
      unfold withFlags; bv_decide
    have e := congrArg (·.getLsbD (i - 12)) e
    simp only [BitVec.getLsbD_extractLsb', show 12 + (i - 12) = i by omega] at e
    by_cases h' : i < 64
    · simpa only [show i - 12 < 52 by omega, decide_true, Bool.true_and] using e
    · rw [BitVec.getLsbD_of_ge _ _ (by omega), BitVec.getLsbD_of_ge _ _ (by omega)]

@[isakit_effect] theorem withFlags_withFlags :
    withFlags (withFlags f x) y = withFlags f y := by
  unfold withFlags
  bv_decide

end

/-- A register whose bits are those of `f` other than the status flags. -/
theorem eq_withFlags (e f : BitVec 64) (x : Flags) (h₀ : e.getLsbD 0 = x.CF)
    (h₁ : e.getLsbD 1 = f.getLsbD 1) (h₂ : e.getLsbD 2 = x.PF)
    (h₃ : e.getLsbD 3 = f.getLsbD 3) (h₄ : e.getLsbD 4 = x.AF)
    (h₅ : e.getLsbD 5 = f.getLsbD 5) (h₆ : e.getLsbD 6 = x.ZF) (h₇ : e.getLsbD 7 = x.SF)
    (h₈ : e.extractLsb' 8 3 = f.extractLsb' 8 3) (h₁₁ : e.getLsbD 11 = x.OF)
    (h₁₂ : e.extractLsb' 12 4 = f.extractLsb' 12 4) (h₁₆ : e.getLsbD 16 = f.getLsbD 16)
    (h₁₇ : e.extractLsb' 17 47 = f.extractLsb' 17 47) : e = withFlags f x := by
  unfold withFlags
  bv_decide

/-- An instruction clears the resume flag. -/
@[isakit_effect] theorem clear_resume (f : BitVec 64) (h : f.getLsbD 16 = false) :
    @HAppend.hAppend (BitVec 48) (BitVec 16) (BitVec 64) _
      (@HAppend.hAppend (BitVec 47) (BitVec 1) (BitVec 48) _ (f.extractLsb' 17 47) 0#1)
      (f.extractLsb' 0 16) = f := by
  bv_decide

open Lean Meta Simp

/-- Reads a bit of RFLAGS that is not a status flag. -/
simproc [isakit_effect] readOther (BitVec.getLsbD (withFlags _ _) _) := fun e => do
  let_expr BitVec.getLsbD _ r i ← e | return .continue
  let_expr withFlags f x ← r | return .continue
  let some iv ← Nat.fromExpr? i | return .continue
  if [0, 2, 4, 6, 7, 11].contains iv then return .continue
  let h ← mkAppM ``withFlags_other #[f, x, mkNatLit iv, ← mkEqRefl (mkConst ``Bool.false)]
  let r ← mkAppM ``BitVec.getLsbD #[f, i]
  return .visit { expr := r, proof? := ← mkExpectedTypeHint h (← mkEq e r) }

/-- The part of the concatenation `x` that holds its bit `i`, and a proof. The
simprocs for bits would visit all of `x`. -/
partial def bitOf (x : Expr) (i : Nat) : MetaM (Expr × Expr) := do
  let whole ← mkAppM ``BitVec.getLsbD #[x, mkNatLit i]
  let leaf := do return (whole, ← mkEqRefl whole)
  match_expr x with
  | HAppend.hAppend _ ty _ _ a b =>
    let some m ← getNatValue? (← whnfR ty).appArg! | leaf
    if i < m then
      let h ← mkAppM ``getLsbD_append_of_lt
        #[a, b, mkNatLit i, ← mkDecideProof (← mkAppM ``LT.lt #[mkNatLit i, mkNatLit m])]
      let (r, hr) ← bitOf b i
      return (r, ← mkEqTrans h hr)
    let j := i - m
    let h ← mkAppM ``getLsbD_append_of_add #[a, b, mkNatLit i, mkNatLit j,
      ← mkDecideProof (← mkEq (← mkAppM ``HAdd.hAdd #[mkNatLit m, mkNatLit j]) (mkNatLit i))]
    let (r, hr) ← bitOf a j
    return (r, ← mkEqTrans h hr)
  | _ => leaf

/-- The part of the concatenation `x` that holds `l` bits from `s`, and a proof. -/
partial def partOf (x : Expr) (s l : Nat) : MetaM (Expr × Expr) := do
  let whole ← mkAppM ``BitVec.extractLsb' #[mkNatLit s, mkNatLit l, x]
  let leaf := do return (whole, ← mkEqRefl whole)
  match_expr x with
  | HAppend.hAppend _ ty _ _ a b =>
    let some m ← getNatValue? (← whnfR ty).appArg! | leaf
    if s + l ≤ m then
      let le ← mkAppM ``LE.le #[← mkAppM ``HAdd.hAdd #[mkNatLit s, mkNatLit l], mkNatLit m]
      let h ← mkAppM ``extract_append_low #[a, b, ← mkDecideProof le]
      let (r, hr) ← partOf b s l
      return (r, ← mkEqTrans h hr)
    if m ≤ s then
      let r := s - m
      let eq ← mkEq (← mkAppM ``HAdd.hAdd #[mkNatLit m, mkNatLit r]) (mkNatLit s)
      let h ← mkAppOptM ``extract_append_high #[none, none, none, mkNatLit l, none, a, b,
        ← mkDecideProof eq]
      let (r, hr) ← partOf a r l
      return (r, ← mkEqTrans h hr)
    leaf
  | _ => leaf

/-- Writes the concatenation of the bits of RFLAGS as the register before with other
status flags. -/
simproc [isakit_effect] foldFlags (_ ++ _) := fun e => do
  let_expr HAppend.hAppend _ _ ty _ _ _ ← e | return .continue
  let_expr BitVec w ← ty | return .continue
  let some 64 ← getNatValue? w | return .continue
  -- The register whose high bits the concatenation keeps.
  let some high := e.find? fun x => x.isAppOfArity ``BitVec.extractLsb' 4 &&
      x.getArg! 1 == mkNatLit 17 && x.getArg! 2 == mkNatLit 47 | return .continue
  let f := high.appArg!
  let after (r : Expr × Expr) : SimpM Simp.Result := do
    ({ expr := r.1, proof? := r.2 } : Simp.Result).mkEqTrans (← simp r.1)
  let bit (x : Expr) (i : Nat) := do after (← bitOf x i)
  let part (x : Expr) (s l : Nat) := do after (← partOf x s l)
  -- A proof that the concatenation and the register have the same bits.
  let same (a b : Simp.Result) : MetaM (Option Expr) := do
    if a.expr == b.expr then some <$> mkEqTrans (← a.getProof) (← mkEqSymm (← b.getProof))
    else return none
  let mut flags := #[]
  let mut changed := false
  for i in [0, 2, 4, 6, 7, 11] do
    let r ← bit e i
    flags := flags.push r
    if r.expr != (← bit f i).expr then changed := true
  unless changed do return .continue
  let x := mkAppN (mkConst ``Flags.mk) (flags.map (·.expr))
  let some h₁ ← same (← bit e 1) (← bit f 1) | return .continue
  let some h₃ ← same (← bit e 3) (← bit f 3) | return .continue
  let some h₅ ← same (← bit e 5) (← bit f 5) | return .continue
  let some h₈ ← same (← part e 8 3) (← part f 8 3) | return .continue
  let some h₁₂ ← same (← part e 12 4) (← part f 12 4) | return .continue
  let some h₁₆ ← same (← bit e 16) (← bit f 16) | return .continue
  let some h₁₇ ← same (← part e 17 47) (← part f 17 47) | return .continue
  let hs ← flags.mapM (·.getProof)
  let proof := mkAppN (mkConst ``eq_withFlags) #[e, f, x, hs[0]!, h₁, hs[1]!, h₃, hs[2]!, h₅,
    hs[3]!, hs[4]!, h₈, hs[5]!, h₁₂, h₁₆, h₁₇]
  return .done { expr := mkApp2 (mkConst ``withFlags) f x, proof? := proof }

end Isakit.X86
