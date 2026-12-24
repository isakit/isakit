import Isakit.Carry
import Isakit.Exec
import Std.Tactic.BVDecide

/-!
The lemmas and simprocs of `isakit_effect` that state the results and the flags of
arithmetic in terms of its operands. A specification computes a sum in more bits
than the operands have, truncates it, and compares the two to find the flags.
-/

namespace Isakit

theorem extract_add {n m : Nat} (h : n ≤ m) (x y : BitVec m) :
    (x + y).extractLsb' 0 n = x.extractLsb' 0 n + y.extractLsb' 0 n := by
  apply BitVec.eq_of_toNat_eq
  simp only [BitVec.extractLsb'_toNat, BitVec.toNat_add, Nat.shiftRight_zero,
    Nat.mod_mod_of_dvd _ (Nat.pow_dvd_pow 2 h), Nat.mod_add_mod, Nat.add_mod_mod]

theorem extract_sub {n m : Nat} (h : n ≤ m) (x y : BitVec m) :
    (x - y).extractLsb' 0 n = x.extractLsb' 0 n - y.extractLsb' 0 n := by
  apply BitVec.eq_of_toNat_eq
  have hd := Nat.pow_dvd_pow 2 h
  have hp := Nat.two_pow_pos n
  have hx := x.isLt
  have hy := y.isLt
  simp only [BitVec.extractLsb'_toNat, BitVec.toNat_sub, Nat.shiftRight_zero]
  rw [Nat.mod_mod_of_dvd _ hd]
  obtain ⟨c, hc⟩ := hd
  have hy' := Nat.div_add_mod y.toNat (2 ^ n)
  have hle : y.toNat / 2 ^ n < c := by
    rw [Nat.div_lt_iff_lt_mul hp, Nat.mul_comm, ← hc]; exact hy
  have hr := Nat.mod_lt y.toNat hp
  have e : 2 ^ m - y.toNat + x.toNat =
      (2 ^ n - y.toNat % 2 ^ n + x.toNat) + 2 ^ n * (c - 1 - y.toNat / 2 ^ n) := by
    have : 2 ^ n * c = 2 ^ n * (c - 1 - y.toNat / 2 ^ n) + 2 ^ n * (y.toNat / 2 ^ n) + 2 ^ n := by
      rw [← Nat.mul_add, ← Nat.mul_succ]; congr 1; omega
    omega
  rw [e, Nat.add_mul_mod_self_left, Nat.add_mod, Nat.add_mod (2 ^ n - _) (x.toNat % _),
    Nat.mod_mod]

theorem extract_neg {n m : Nat} (h : n ≤ m) (x : BitVec m) :
    (-x).extractLsb' 0 n = -x.extractLsb' 0 n := by
  rw [← BitVec.zero_sub, extract_sub h, ← BitVec.zero_sub]
  congr 1

theorem extract_self {n : Nat} (x : BitVec n) : x.extractLsb' 0 n = x :=
  BitVec.extractLsb'_eq_self

theorem extract_append_low {n k s l : Nat} (x : BitVec k) (y : BitVec n)
    (h : s + l ≤ n) : (x ++ y).extractLsb' s l = y.extractLsb' s l := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  simp only [BitVec.getLsbD_extractLsb', BitVec.getLsbD_append, hi, decide_true,
    Bool.true_and, show s + i < n by omega, ite_true]

theorem extract_append_high {n k s l r : Nat} (x : BitVec k) (y : BitVec n)
    (h : n + r = s) : (x ++ y).extractLsb' s l = x.extractLsb' r l := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  simp only [BitVec.getLsbD_extractLsb', BitVec.getLsbD_append, hi, decide_true,
    Bool.true_and, show ¬ s + i < n by omega, ite_false]
  congr 1
  omega

theorem extract_append_cut {n k l r : Nat} (x : BitVec k) (y : BitVec n)
    (h : n + r = l) :
    (x ++ y).extractLsb' 0 l = (x.extractLsb' 0 r ++ y).cast (by omega) := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  simp only [BitVec.getLsbD_extractLsb', BitVec.getLsbD_append, BitVec.getLsbD_cast,
    Nat.zero_add, hi, decide_true, Bool.true_and]
  split
  · rfl
  · simp only [show i - n < r by omega, decide_true, Bool.true_and]

theorem extract_extract {n s l s' l' r : Nat} (x : BitVec n) (h : s' + l' ≤ l)
    (h' : s + s' = r) :
    (x.extractLsb' s l).extractLsb' s' l' = x.extractLsb' r l' := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  simp only [BitVec.getLsbD_extractLsb', hi, decide_true, Bool.true_and,
    show s' + i < l by omega, ← h', Nat.add_assoc]

theorem msb_extract {n s l i : Nat} (x : BitVec n) (h : 0 < l) (h' : s + l - 1 = i) :
    (x.extractLsb' s l).msb = x.getLsbD i := by
  subst h'
  rw [BitVec.msb_eq_getLsbD_last, BitVec.getLsbD_extractLsb',
    decide_eq_true (by omega : l - 1 < l), Bool.true_and,
    show s + (l - 1) = s + l - 1 by omega]

theorem append_zero_eq_shift (k l : Nat) (x : BitVec (l + k)) :
    x.extractLsb' 0 l ++ 0#k = x <<< k := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  simp only [BitVec.getLsbD_append, BitVec.getLsbD_extractLsb', BitVec.getLsbD_shiftLeft,
    BitVec.getLsbD_zero, hi, decide_true, Bool.true_and]
  by_cases h : i < k
  · simp [h]
  · simp [h, show i - k < l by omega]

theorem zero_append_eq_shift (k l : Nat) (x : BitVec (k + l)) :
    0#k ++ x.extractLsb' k l = x >>> k := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  simp only [BitVec.getLsbD_append, BitVec.getLsbD_extractLsb', BitVec.getLsbD_ushiftRight,
    BitVec.getLsbD_zero]
  by_cases h : i < l
  · simp [h]
  · simp [h, BitVec.getLsbD_of_ge x (k + i) (by omega)]

theorem append_eq_rotateLeft (k l : Nat) (hk : 0 < k) (x : BitVec (k + l)) :
    x.extractLsb' 0 k ++ x.extractLsb' k l = x.rotateLeft l := by
  apply BitVec.eq_of_getLsbD_eq
  intro i hi
  rw [BitVec.getLsbD_append, BitVec.getLsbD_rotateLeft, Nat.mod_eq_of_lt (by omega : l < k + l)]
  by_cases h : i < l
  · simp [h]
  · simp [h, hi, show i - l < k by omega]

theorem msb_append_high {n k : Nat} (x : BitVec n) (y : BitVec k) (h : 0 < n) :
    (x ++ y).msb = x.msb := by
  rw [BitVec.msb_append, ite_eq_right (by omega)]

theorem msb_ofBool (b : Bool) : (BitVec.ofBool b).msb = b := by
  cases b <;> rfl

theorem sub_sub_literal {n : Nat} (x a b c : BitVec n) (h : a + b = c) :
    x - a - b = x - c := by
  subst h
  rw [BitVec.sub_eq_add_neg, BitVec.sub_eq_add_neg, BitVec.sub_eq_add_neg, BitVec.neg_add,
    BitVec.sub_eq_add_neg, BitVec.add_assoc]

/-! A later write of an element replaces an earlier one. -/

theorem update_update {α β : Type} [DecidableEq α] (f : α → β) (i : α) (a b : β) :
    update (update f i a) i b = update f i b := by
  funext j
  simp only [update]
  split <;> rfl

theorem update_congr {α β : Type} [DecidableEq α] {f g : α → β} {i j : α} (a b : β)
    (h : update f i b = update g i b) :
    update (update f j a) i b = update (update g j a) i b := by
  funext k
  have := congrFun h k
  simp only [update] at this ⊢
  split <;> simp_all

theorem add_neg_literal {n : Nat} (x a b : BitVec n) (h : 0#n - a = b) :
    x + a = x - b := by
  subst h
  rw [BitVec.sub_eq_add_neg, BitVec.zero_sub, BitVec.neg_neg]

theorem getLsbD_low {m : Nat} (n i : Nat) (h : i < n) (x : BitVec m) :
    x.getLsbD i = (x.extractLsb' 0 n).getLsbD i := by
  simp [h]

theorem getLsbD_top {n i : Nat} (h : i + 1 = n) (x : BitVec n) :
    x.getLsbD i = x.msb := by
  subst h
  rw [BitVec.msb_eq_getLsbD_last]
  rfl

open Lean Meta Simp

private def decideProof (p : Expr) : MetaM Expr := mkDecideProof p

/-- Whether an operand of a sum is an append, as when the sum has more bits than
its operands had. An append of low literal bits is a shifted operand of the width
of the sum. -/
private partial def isWide (e : Expr) : Bool :=
  match_expr e with
  | HAdd.hAdd _ _ _ _ a b => isWide a || isWide b
  | HSub.hSub _ _ _ _ a b => isWide a || isWide b
  | Neg.neg _ _ a => isWide a
  | HAppend.hAppend _ _ _ _ _ b => !(b.isAppOf ``BitVec.ofNat || b.isAppOf ``OfNat.ofNat)
  | _ => false

/-- Truncates a sum or a difference by truncating its operands, and selects the
part of an append, an extract, or a literal. -/
simproc [isakit_effect] reduceExtract (BitVec.extractLsb' _ _ _) := fun e => do
  let_expr BitVec.extractLsb' w s l x ← e | return .continue
  let some sv ← Nat.fromExpr? s | return .continue
  let some lv ← Nat.fromExpr? l | return .continue
  if let some ⟨_, v⟩ ← getBitVecValue? x then
    let r := toExpr (v.extractLsb' sv lv)
    return .done { expr := r, proof? := ← decideProof (← mkEq e r) }
  let some wv ← evalNat w |>.run | return .continue
  if sv == 0 && lv == wv then
    return .visit { expr := x, proof? := ← mkAppM ``extract_self #[x] }
  match_expr x with
  | HAdd.hAdd _ _ _ _ a b =>
    unless sv == 0 && lv ≤ wv && isWide x do return .continue
    let h ← mkAppM ``extract_add #[← decideProof (← mkAppM ``LE.le #[l, w]), a, b]
    return .visit { expr := (← inferType h).appArg!, proof? := h }
  | HSub.hSub _ _ _ _ a b =>
    unless sv == 0 && lv ≤ wv && isWide x do return .continue
    let h ← mkAppM ``extract_sub #[← decideProof (← mkAppM ``LE.le #[l, w]), a, b]
    return .visit { expr := (← inferType h).appArg!, proof? := h }
  | Neg.neg _ _ a =>
    unless sv == 0 && lv ≤ wv && isWide x do return .continue
    let h ← mkAppM ``extract_neg #[← decideProof (← mkAppM ``LE.le #[l, w]), a]
    return .visit { expr := (← inferType h).appArg!, proof? := h }
  | HAppend.hAppend _ ty _ _ a b =>
    let_expr BitVec m ← ty | return .continue
    let some mv ← evalNat m |>.run | return .continue
    if sv + lv ≤ mv then
      let h ← mkAppM ``extract_append_low
        #[a, b, ← decideProof (← mkAppM ``LE.le #[← mkAppM ``HAdd.hAdd #[s, l], m])]
      return .visit { expr := (← inferType h).appArg!, proof? := h }
    if mv ≤ sv then
      let r := mkNatLit (sv - mv)
      let h ← mkAppOptM ``extract_append_high #[none, none, none, l, none, a, b,
        ← decideProof (← mkEq (← mkAppM ``HAdd.hAdd #[m, r]) s)]
      return .visit { expr := (← inferType h).appArg!, proof? := h }
    unless sv == 0 do return .continue
    let r := mkNatLit (lv - mv)
    let h ← mkAppM ``extract_append_cut
      #[a, b, ← decideProof (← mkEq (← mkAppM ``HAdd.hAdd #[m, r]) l)]
    let high ← mkAppM ``BitVec.extractLsb' #[mkNatLit 0, r, a]
    let .const ``BitVec _ := ty.getAppFn | return .continue
    let new ← mkAppOptM ``HAppend.hAppend
      #[mkApp (mkConst ``BitVec) r, ty, mkApp (mkConst ``BitVec) l, none, high, b]
    return .visit { expr := new, proof? := ← mkExpectedTypeHint h (← mkEq e new) }
  | BitVec.extractLsb' _ s₁ l₁ y =>
    let some s₁v ← Nat.fromExpr? s₁ | return .continue
    let some l₁v ← Nat.fromExpr? l₁ | return .continue
    unless sv + lv ≤ l₁v do return .continue
    let r := mkNatLit (s₁v + sv)
    let h ← mkAppM ``extract_extract
      #[y, ← decideProof (← mkAppM ``LE.le #[← mkAppM ``HAdd.hAdd #[s, l], l₁]),
        ← decideProof (← mkEq (← mkAppM ``HAdd.hAdd #[s₁, s]) r)]
    return .visit { expr := (← inferType h).appArg!, proof? := h }
  | _ => return .continue

/-- The array `f` without its last write of the element `i`, and a proof that a write
`b` of the element makes the two equal. Every index is a literal. -/
partial def removeWrite (α β inst f i b : Expr) : MetaM (Option (Expr × Expr)) := do
  let_expr update _ _ _ g j a := f | return none
  let some ⟨n, iv⟩ ← getBitVecValue? i | return none
  let some ⟨m, jv⟩ ← getBitVecValue? j | return none
  unless m == n do return none
  if jv.toNat == iv.toNat then
    return some (g, mkAppN (mkConst ``update_update) #[α, β, inst, g, i, a, b])
  let some (g', h) ← removeWrite α β inst g i b | return none
  return some (mkAppN (mkConst ``update) #[α, β, inst, g', j, a],
    mkAppN (mkConst ``update_congr) #[α, β, inst, g, g', i, j, a, b, h])

/-- Removes an earlier write of an element, which may have writes of other elements
after it. -/
simproc [isakit_effect] updateAgain (update _ _ _) := fun e => do
  let_expr update α β inst f i b ← e | return .continue
  let some (f', h) ← removeWrite α β inst f i b | return .continue
  return .visit { expr := mkAppN (mkConst ``update) #[α, β, inst, f', i, b], proof? := h }

/-- A condition with the same cases. The lemma `ite_self` compares the cases by
unfolding them, which is slow for the appends that a store writes. -/
simproc [isakit_effect] iteSame (ite _ _ _) := fun e => do
  let_expr ite _ p i a b ← e | return .continue
  unless a == b do return .continue
  return .visit { expr := a, proof? := ← mkAppOptM ``ite_self #[none, p, i, a] }

/-- The low bits of a value above zeros, or its high bits below them, are a shift of
the value, and the low bits above the high ones are a rotation. -/
simproc [isakit_effect] shiftAppend (_ ++ _) := fun e => do
  let_expr HAppend.hAppend _ _ _ _ a b ← e | return .continue
  let shift (x zeros : Expr) (left : Bool) : SimpM Step := do
    let_expr BitVec.extractLsb' w s l y ← x | return .continue
    let some ⟨k, v⟩ ← getBitVecValue? zeros | return .continue
    let some wv ← evalNat w |>.run | return .continue
    let some sv ← Nat.fromExpr? s | return .continue
    let some lv ← Nat.fromExpr? l | return .continue
    unless v == 0 && 0 < k && lv + k == wv && sv == (if left then 0 else k) do return .continue
    let new ← mkAppM (if left then ``HShiftLeft.hShiftLeft else ``HShiftRight.hShiftRight)
      #[y, mkNatLit k]
    let h ← mkAppOptM (if left then ``append_zero_eq_shift else ``zero_append_eq_shift)
      #[mkNatLit k, l, y]
    return .visit { expr := new, proof? := ← mkExpectedTypeHint h (← mkEq e new) }
  match_expr a with
  | BitVec.extractLsb' w s k x =>
    let_expr BitVec.extractLsb' _ s' l y ← b | return ← shift a b true
    let some wv ← evalNat w |>.run | return .continue
    let some sv ← Nat.fromExpr? s | return .continue
    let some kv ← Nat.fromExpr? k | return .continue
    let some sv' ← Nat.fromExpr? s' | return .continue
    let some lv ← Nat.fromExpr? l | return .continue
    unless x == y && sv == 0 && sv' == kv && kv + lv == wv && 0 < kv && 0 < lv do
      return .continue
    let new ← mkAppM ``BitVec.rotateLeft #[x, l]
    let h ← mkAppOptM ``append_eq_rotateLeft
      #[k, l, ← decideProof (← mkAppM ``LT.lt #[mkNatLit 0, k]), x]
    return .visit { expr := new, proof? := ← mkExpectedTypeHint h (← mkEq e new) }
  | _ => shift b a false

/-- An addition of a literal whose top bit is set is a subtraction. -/
simproc [isakit_effect] addNegative ((_ + _ : BitVec _)) := fun e => do
  let_expr HAdd.hAdd _ _ _ _ x a ← e | return .continue
  let some ⟨n, av⟩ ← getBitVecValue? a | return .continue
  unless 1 < n && av.msb do return .continue
  if (← getBitVecValue? x).isSome then return .continue
  let b := toExpr (-av)
  let zero := toExpr (0#n)
  let h ← mkAppM ``add_neg_literal
    #[x, a, b, ← decideProof (← mkEq (← mkAppM ``HSub.hSub #[zero, a]) b)]
  return .visit { expr := (← inferType h).appArg!, proof? := h }

/-- The top bit of a value is its sign, which the flags of a result use. -/
simproc ↓ [isakit_effect] topBit (BitVec.getLsbD _ _) := fun e => do
  let_expr BitVec.getLsbD w x i ← e | return .continue
  let some iv ← Nat.fromExpr? i | return .continue
  let some wv ← evalNat w |>.run | return .continue
  if iv + 1 == wv && 1 < wv then
    let h ← mkAppM ``getLsbD_top #[← decideProof (← mkEq (← mkAppM ``HAdd.hAdd #[i, mkNatLit 1]) w), x]
    return .visit { expr := (← inferType h).appArg!, proof? := h }
  return .continue

/-- Two subtractions of literals are one. -/
simproc [isakit_effect] reduceSubSub ((_ - _ - _ : BitVec _)) := fun e => do
  let_expr HSub.hSub _ _ _ _ y b ← e | return .continue
  let_expr HSub.hSub _ _ _ _ x a ← y | return .continue
  let some ⟨n, av⟩ ← getBitVecValue? a | return .continue
  let some ⟨m, bv⟩ ← getBitVecValue? b | return .continue
  if h : m = n then
    let c := toExpr (av + h ▸ bv)
    let proof ← mkAppM ``sub_sub_literal
      #[x, a, b, c, ← decideProof (← mkEq (← mkAppM ``HAdd.hAdd #[a, b]) c)]
    return .visit { expr := (← inferType proof).appArg!, proof? := proof }
  return .continue

/-- The sign of an extract is a bit of its operand. -/
simproc [isakit_effect] signExtract (BitVec.msb _) := fun e => do
  let_expr BitVec.msb _ x ← e | return .continue
  let_expr BitVec.extractLsb' _ s l y ← x | return .continue
  let some sv ← Nat.fromExpr? s | return .continue
  let some lv ← Nat.fromExpr? l | return .continue
  unless 0 < lv do return .continue
  let i := mkNatLit (sv + lv - 1)
  let h ← mkAppM ``msb_extract #[y, ← decideProof (← mkAppM ``LT.lt #[mkNatLit 0, l]),
    ← decideProof (← mkEq (← mkAppM ``HSub.hSub #[← mkAppM ``HAdd.hAdd #[s, l], mkNatLit 1]) i)]
  return .visit { expr := (← inferType h).appArg!, proof? := h }

/-- The instance of `decide` keeps the terms that simp rewrites in its
proposition, and lemmas about `decide` do not match it. This takes the instance
of the proposition. -/
dsimproc [isakit_effect] decideInstance (Decidable.decide _) := fun e => do
  let_expr Decidable.decide p i ← e | return .continue
  let some i' ← synthInstance? (mkApp (mkConst ``Decidable) p) | return .continue
  if i == i' then return .continue
  return .visit (mkApp2 e.appFn!.appFn! p i')

/-- The sign of an append is that of its high part. -/
simproc [isakit_effect] signAppend (BitVec.msb _) := fun e => do
  let_expr BitVec.msb _ x ← e | return .continue
  match_expr x with
  | HAppend.hAppend ty _ _ _ a b =>
    let_expr BitVec n ← ty | return .continue
    let some nv ← evalNat n |>.run | return .continue
    unless 0 < nv do return .continue
    let h ← mkAppM ``msb_append_high #[a, b, ← decideProof (← mkAppM ``LT.lt #[mkNatLit 0, n])]
    return .visit { expr := (← inferType h).appArg!, proof? := h }
  | BitVec.ofBool b => return .visit { expr := b, proof? := ← mkAppM ``msb_ofBool #[b] }
  | _ => return .continue

/-- The sign of a literal. -/
simproc [isakit_effect] reduceSign (BitVec.msb _) := fun e => do
  let_expr BitVec.msb _ x ← e | return .continue
  let some ⟨_, v⟩ ← getBitVecValue? x | return .continue
  let r := toExpr v.msb
  return .done { expr := r, proof? := ← decideProof (← mkEq e r) }

/-- A bit of a wide sum is one of the truncated sum. -/
simproc [isakit_effect] lowBit (BitVec.getLsbD _ _) := fun e => do
  let_expr BitVec.getLsbD _ x i ← e | return .continue
  unless isWide x && !x.isAppOf ``HAppend.hAppend do return .continue
  let some iv ← Nat.fromExpr? i | return .continue
  let n := mkNatLit (iv + 1)
  let h ← mkAppM ``getLsbD_low #[n, i, ← decideProof (← mkAppM ``LT.lt #[i, n]), x]
  return .visit { expr := (← inferType h).appArg!, proof? := h }

/-! The carry and the overflow of the sums of a width, from the comparison of
the truncated sum, extended again, with the sum of the extended operands. -/
macro "flag_lemmas" n:num m₁:num m₂:num : command => do
  let ones := Lean.Syntax.mkNumLit (toString (2 ^ n.getNat - 1))
  let id (s : String) := Lean.mkIdent (Lean.Name.mkSimple s!"{s}_{n.getNat}")
  `(
  @[isakit_effect] theorem $(id "not_add_one") (y : BitVec $n) :
      (y ^^^ BitVec.ofNat $n $ones) + 1#$n = -y := by
    bv_decide
  @[isakit_effect] theorem $(id "sign_eq_overflow") (x y : BitVec $n) :
      ((x - y).msb = x.ssubOverflow y) = (y.sle x = true) := by
    bv_decide
  @[isakit_effect] theorem $(id "sign_beq_overflow") (x y : BitVec $n) :
      ((x - y).msb == x.ssubOverflow y) = y.sle x := by
    bv_decide
  @[isakit_effect] theorem $(id "sle_extended") (x y : BitVec $n) :
      (0#1 ++ x : BitVec $m₁).sle (0#1 ++ y) = decide (x ≤ y) := by
    bv_decide
  theorem $(id "sle_extended_literal") (x c : BitVec $n) (k : BitVec $m₁) (h : 0#1 ++ c = k) :
      (0#1 ++ x : BitVec $m₁).sle k = decide (x ≤ c) := by
    bv_decide
  theorem $(id "sle_literal_extended") (x c : BitVec $n) (k : BitVec $m₁) (h : 0#1 ++ c = k) :
      k.sle (0#1 ++ x : BitVec $m₁) = decide (c ≤ x) := by
    bv_decide
  @[isakit_effect] theorem $(id "carry_add") (x y : BitVec $n) :
      ((0#2 ++ (x + y) : BitVec $m₂) == (0#2 ++ x : BitVec $m₂) + (0#2 ++ y : BitVec $m₂)) = !decide (x + y < x) := by
    bv_decide
  @[isakit_effect] theorem $(id "carry_sub") (x y : BitVec $n) :
      ((0#2 ++ (x - y) : BitVec $m₂) == (0#2 ++ x : BitVec $m₂) + ((0#2 ++ (y ^^^ BitVec.ofNat $n $ones) : BitVec $m₂) + 1#$m₂)) =
        !decide (y ≤ x) := by
    bv_decide
  @[isakit_effect] theorem $(id "borrow_sub") (x y : BitVec $n) :
      ((0#1 ++ (x - y) : BitVec $m₁) == (0#1 ++ x : BitVec $m₁) - (0#1 ++ y : BitVec $m₁)) = decide (y ≤ x) := by
    bv_decide
  @[isakit_effect] theorem $(id "overflow_add") (x y : BitVec $n) (a b : Bool)
      (ha : x.msb = a) (hb : y.msb = b) :
      ((BitVec.ofBool (x + y).msb ++ (x + y) : BitVec $m₁) ==
        (BitVec.ofBool a ++ x : BitVec $m₁) + (BitVec.ofBool b ++ y : BitVec $m₁)) =
        !x.saddOverflow y := by
    bv_decide
  @[isakit_effect] theorem $(id "overflow_sub") (x y : BitVec $n) (a b : Bool)
      (ha : x.msb = a) (hb : y.msb = b) :
      ((BitVec.ofBool (x - y).msb ++ (x - y) : BitVec $m₁) ==
        (BitVec.ofBool a ++ x : BitVec $m₁) - (BitVec.ofBool b ++ y : BitVec $m₁)) =
        !x.ssubOverflow y := by
    bv_decide
  @[isakit_effect] theorem $(id "overflow_sub_not") (x y : BitVec $n) (a b : Bool)
      (ha : x.msb = a) (hb : (y ^^^ BitVec.ofNat $n $ones).msb = b) :
      ((BitVec.ofBool (x - y).msb ++ (x - y) : BitVec $m₁) ==
        (BitVec.ofBool a ++ x : BitVec $m₁) +
          ((BitVec.ofBool b ++ (y ^^^ BitVec.ofNat $n $ones) : BitVec $m₁) + 1#$m₁)) =
        !x.ssubOverflow y := by
    bv_decide
  @[isakit_effect] theorem $(id "carry_add_imm") (x c : BitVec $n) (k : BitVec $m₂)
      (h : 0#2 ++ c = k) :
      ((0#2 ++ (x + c) : BitVec $m₂) == (0#2 ++ x : BitVec $m₂) + k) = !decide (x + c < x) := by
    bv_decide
  @[isakit_effect] theorem $(id "carry_sub_imm") (x c : BitVec $n) (k : BitVec $m₂)
      (h : 0#2 ++ (c ^^^ BitVec.allOnes $n) + 1#$m₂ = k) :
      ((0#2 ++ (x - c) : BitVec $m₂) == (0#2 ++ x : BitVec $m₂) + k) = !decide (c ≤ x) := by
    bv_decide
  @[isakit_effect] theorem $(id "carry_sub_zero") (x : BitVec $n) (k : BitVec $m₂)
      (h : 0#2 ++ BitVec.allOnes $n + 1#$m₂ = k) :
      ((0#2 ++ x : BitVec $m₂) == (0#2 ++ x : BitVec $m₂) + k) = false := by
    bv_decide
  @[isakit_effect] theorem $(id "borrow_sub_imm") (x c : BitVec $n) (k : BitVec $m₁)
      (h : 0#1 ++ c = k) :
      ((0#1 ++ (x - c) : BitVec $m₁) == (0#1 ++ x : BitVec $m₁) - k) = decide (c ≤ x) := by
    bv_decide
  @[isakit_effect] theorem $(id "overflow_add_imm") (x c : BitVec $n) (k : BitVec $m₁) (a : Bool)
      (ha : x.msb = a) (h : BitVec.ofBool c.msb ++ c = k) :
      ((BitVec.ofBool (x + c).msb ++ (x + c) : BitVec $m₁) == (BitVec.ofBool a ++ x : BitVec $m₁) + k) =
        !x.saddOverflow c := by
    bv_decide
  @[isakit_effect] theorem $(id "overflow_sub_imm") (x c : BitVec $n) (k : BitVec $m₁) (a : Bool)
      (ha : x.msb = a) (h : BitVec.ofBool c.msb ++ c = k) :
      ((BitVec.ofBool (x - c).msb ++ (x - c) : BitVec $m₁) == (BitVec.ofBool a ++ x : BitVec $m₁) - k) =
        !x.ssubOverflow c := by
    bv_decide
  )

/-! A condition that simp decides selects its case before simp enters the cases. -/
attribute [isakit_effect ↓] reduceIte

/-! Facts of core about literals and about projections of conditional results. -/
attribute [isakit_effect] Nat.reduceLT BitVec.reduceLT BitVec.reduceLE
  BitVec.reduceAllOnes BitVec.reduceAppend BitVec.reduceEq BitVec.reduceBEq BitVec.reduceXOr
  BitVec.reduceNeg BitVec.xor_self BitVec.zero_or BitVec.sub_zero
  Bool.not_not Bool.and_self forall_const implies_true true_implies
  Bool.not_eq_true Bool.not_eq_true' Bool.and_eq_true Bool.or_eq_true
  Bool.or_eq_false_iff Bool.and_eq_false_iff
  Bool.not_eq_eq_eq_not bne_eq_false_iff_eq beq_eq_false_iff_ne ne_eq
  decide_eq_true_eq decide_eq_false_iff_not decide_true decide_false
  not_false_eq_true not_true_eq_false false_implies Bool.not_eq_false or_false false_or or_true true_or
  and_true true_and and_false false_and BitVec.not_le BitVec.not_lt BitVec.reduceReplicate
  BitVec.reduceSLT BitVec.reduceSLE BitVec.reduceULT BitVec.reduceULE

open Lean Meta Simp in
/-- Subtracts literals, as those of the PC and the base of a program. The proof decides
the equation, since the kernel may count to an address when it unfolds the subtraction
in a larger term. -/
simproc [isakit_effect] reduceSubLiterals ((_ - _ : BitVec _)) := fun e => do
  let_expr HSub.hSub _ _ _ _ a b ← e | return .continue
  let some ⟨w, av⟩ ← getBitVecValue? a | return .continue
  let some ⟨w', bv⟩ ← getBitVecValue? b | return .continue
  if hw : w' = w then
    let value := toExpr (av - hw ▸ bv)
    return .done { expr := value, proof? := ← mkDecideProof (← mkEq e value) }
  return .continue

/-- A bit that is extended to a register and truncated again. -/
@[isakit_effect] theorem extend_bit (b : Bool) (n : Nat) (h : 0 < n) :
    ((BitVec.ofBool b).setWidth n).getLsbD 0 = b := by
  simp [h]

@[isakit_effect] theorem fst_ite {α β : Type} (c : Prop) [Decidable c] (a b : α × β) :
    (if c then a else b).1 = if c then a.1 else b.1 := apply_ite ..

@[isakit_effect] theorem snd_ite {α β : Type} (c : Prop) [Decidable c] (a b : α × β) :
    (if c then a else b).2 = if c then a.2 else b.2 := apply_ite ..

@[isakit_effect] theorem toNat_ite_eq {n : Nat} (c : Prop) [Decidable c]
    (a b : BitVec n) (k : Nat) : ((if c then a else b).toNat = k) =
      if c then a.toNat = k else b.toNat = k := by
  split <;> rfl

@[isakit_effect] theorem toNat_bit_eq_zero (b : Bool) :
    ((BitVec.ofBool b).setWidth 32).toNat = 0 ↔ b = false := by
  cases b <;> simp

/-- The test of whether a stack pointer is a multiple of 16. -/
@[isakit_effect] theorem eq_sub_low (x : BitVec 64) :
    (x = x - @HAppend.hAppend (BitVec 60) (BitVec 4) (BitVec 64) _ 0#60 (x.extractLsb' 0 4)) ↔
      x.extractLsb' 0 4 = 0#4 := by
  constructor <;> intro h <;> bv_decide

@[isakit_effect] theorem ite_true_else (c p : Prop) [Decidable c] :
    (if c then True else p) = (¬c → p) := by
  by_cases h : c <;> simp [h]

/-! The opposite of a comparison, as of a borrow that Arm keeps as a carry. -/

@[isakit_effect] theorem not_decide_le {n : Nat} (x y : BitVec n) :
    (!decide (x ≤ y)) = decide (y < x) := by
  rw [← decide_not, decide_eq_decide, BitVec.not_le]

@[isakit_effect] theorem not_decide_lt {n : Nat} (x y : BitVec n) :
    (!decide (x < y)) = decide (y ≤ x) := by
  rw [← decide_not, decide_eq_decide, BitVec.not_lt]

/-- Signed comparisons in terms of one of them. -/
@[isakit_effect] theorem slt_eq_not_sle {n : Nat} (x y : BitVec n) :
    x.slt y = !y.sle x := by
  simp only [BitVec.slt, BitVec.sle, ← decide_not, Int.not_le]

/-- The comparison of two values by their difference. -/
@[isakit_effect] theorem sub_eq_zero_iff {n : Nat} (x y : BitVec n) :
    (x - y = 0#n) = (x = y) := by
  apply propext
  constructor <;> intro h
  · have := congrArg (· + y) h
    simpa only [BitVec.sub_add_cancel, BitVec.zero_add] using this
  · rw [h, BitVec.sub_self]

/-- The offset of the PC from the base of another program. -/
@[isakit_effect] theorem add_sub_sub_same {n : Nat} (x a b : BitVec n) :
    x + a - (x - b) = a + b := by
  rw [BitVec.add_comm x a, BitVec.sub_eq_add_neg, BitVec.neg_sub, BitVec.add_assoc,
    ← BitVec.add_assoc x, BitVec.add_right_neg, BitVec.zero_add]

@[isakit_effect] theorem sub_beq_zero {n : Nat} (x y : BitVec n) :
    (x - y == 0#n) = (x == y) := by
  rw [Bool.eq_iff_iff, beq_iff_eq, beq_iff_eq, sub_eq_zero_iff]

/-- A shifted or extended operand of a comparison whose complement the
specification takes before the shift. -/
@[isakit_effect] theorem add_neg_eq_sub {n : Nat} (x y : BitVec n) : x + -y = x - y :=
  (BitVec.sub_eq_add_neg x y).symm

/-- A flag of a register that depends on a condition. The bits above the flags are
those of addresses, whose tests have lemmas of their own. -/
@[isakit_effect] theorem getLsbD_ite {n : Nat} (c : Prop) [Decidable c] (x y : BitVec n)
    (i : Nat) (_ : i < 22) :
    (if c then x else y).getLsbD i = if c then x.getLsbD i else y.getLsbD i := by
  split <;> rfl

@[isakit_effect] theorem msb_ite {n : Nat} (c : Prop) [Decidable c] (x y : BitVec n) :
    (if c then x else y).msb = if c then x.msb else y.msb := by
  split <;> rfl

@[isakit_effect] theorem ite_then_true (c p : Prop) [Decidable c] :
    (if c then p else True) = (c → p) := by
  by_cases h : c <;> simp [h]

flag_lemmas 4 5 6
flag_lemmas 8 9 10
flag_lemmas 16 17 18
flag_lemmas 32 33 34
flag_lemmas 64 65 66

/-! The flags of sums and differences with a carry `c`, which the specification
extends to the width of the sum. Arm subtracts by adding the complement, so its
carry is the opposite of the borrow. -/
macro "carry_lemmas" n:num m₁:num m₂:num k:num k₁:num k₂:num : command => do
  let ones := Lean.Syntax.mkNumLit (toString (2 ^ n.getNat - 1))
  let id (s : String) := Lean.mkIdent (Lean.Name.mkSimple s!"{s}_{n.getNat}")
  `(
  @[isakit_effect] theorem $(id "not_add_flag") (y : BitVec $n) (c : Bool) :
      (y ^^^ BitVec.ofNat $n $ones) + (0#$k ++ BitVec.ofBool c : BitVec $n) =
        -(y + (0#$k ++ BitVec.ofBool !c : BitVec $n)) := by
    bv_decide
  @[isakit_effect] theorem $(id "flag_sub_one") (c : Bool) :
      (0#$k ++ BitVec.ofBool c : BitVec $n) - 1#$n = -(0#$k ++ BitVec.ofBool !c : BitVec $n) := by
    bv_decide
  @[isakit_effect] theorem $(id "carry_adc") (x y : BitVec $n) (c : Bool) :
      ((0#2 ++ (x + (y + (0#$k ++ BitVec.ofBool c : BitVec $n))) : BitVec $m₂) ==
        (0#2 ++ x : BitVec $m₂) + ((0#2 ++ y : BitVec $m₂) + (0#$k₂ ++ BitVec.ofBool c : BitVec $m₂))) =
        !addCarry x y c := by
    unfold addCarry
    bv_decide
  @[isakit_effect] theorem $(id "carry_adc_zero") (x : BitVec $n) (c : Bool) :
      ((0#2 ++ (x + (0#$k ++ BitVec.ofBool c : BitVec $n)) : BitVec $m₂) ==
        (0#2 ++ x : BitVec $m₂) + (0#$k₂ ++ BitVec.ofBool c : BitVec $m₂)) = !addCarry x 0#$n c := by
    unfold addCarry
    bv_decide
  @[isakit_effect] theorem $(id "carry_adc_imm") (x i : BitVec $n) (j : BitVec $m₂) (c : Bool)
      (h : 0#2 ++ i = j) :
      ((0#2 ++ (x + ((0#$k ++ BitVec.ofBool c : BitVec $n) + i)) : BitVec $m₂) ==
        (0#2 ++ x : BitVec $m₂) + ((0#$k₂ ++ BitVec.ofBool c : BitVec $m₂) + j)) =
        !addCarry x i c := by
    unfold addCarry
    bv_decide
  @[isakit_effect] theorem $(id "carry_adc_ones") (x : BitVec $n) (c d : Bool) (h : (!c) = d) :
      ((0#2 ++ (x - (0#$k ++ BitVec.ofBool d : BitVec $n)) : BitVec $m₂) ==
        (0#2 ++ x : BitVec $m₂) + ((0#$k₂ ++ BitVec.ofBool c : BitVec $m₂) + BitVec.ofNat $m₂ $ones)) =
        subBorrow x 0#$n d := by
    unfold subBorrow
    bv_decide
  @[isakit_effect] theorem $(id "carry_sbc") (x y : BitVec $n) (c d : Bool) (h : (!c) = d) :
      ((0#2 ++ (x - (y + (0#$k ++ BitVec.ofBool d : BitVec $n))) : BitVec $m₂) ==
        (0#2 ++ x : BitVec $m₂) + ((0#2 ++ (y ^^^ BitVec.ofNat $n $ones) : BitVec $m₂) +
          (0#$k₂ ++ BitVec.ofBool c : BitVec $m₂))) = subBorrow x y d := by
    unfold subBorrow
    bv_decide
  @[isakit_effect] theorem $(id "carry_ngc") (y : BitVec $n) (c d : Bool) (h : (!c) = d) :
      ((0#2 ++ -(y + (0#$k ++ BitVec.ofBool d : BitVec $n)) : BitVec $m₂) ==
        (0#2 ++ (y ^^^ BitVec.ofNat $n $ones) : BitVec $m₂) + (0#$k₂ ++ BitVec.ofBool c : BitVec $m₂)) =
        subBorrow 0#$n y d := by
    unfold subBorrow
    bv_decide
  @[isakit_effect] theorem $(id "borrow_sbb") (x y : BitVec $n) (b : Bool) :
      ((0#1 ++ (x - (y + (0#$k ++ BitVec.ofBool b : BitVec $n))) : BitVec $m₁) ==
        (0#1 ++ x : BitVec $m₁) - ((0#1 ++ y : BitVec $m₁) + (0#$k₁ ++ BitVec.ofBool b : BitVec $m₁))) =
        !subBorrow x y b := by
    unfold subBorrow
    bv_decide
  @[isakit_effect] theorem $(id "borrow_sbb_zero") (x : BitVec $n) (b : Bool) :
      ((0#1 ++ (x - (0#$k ++ BitVec.ofBool b : BitVec $n)) : BitVec $m₁) ==
        (0#1 ++ x : BitVec $m₁) - (0#$k₁ ++ BitVec.ofBool b : BitVec $m₁)) =
        !subBorrow x 0#$n b := by
    unfold subBorrow
    bv_decide
  @[isakit_effect] theorem $(id "borrow_sbb_same") (b : Bool) :
      ((0#1 ++ -(0#$k ++ BitVec.ofBool b : BitVec $n) : BitVec $m₁) ==
        -(0#$k₁ ++ BitVec.ofBool b : BitVec $m₁)) = !b := by
    bv_decide
  @[isakit_effect] theorem $(id "overflow_adc") (x y : BitVec $n) (c p q : Bool)
      (hp : x.msb = p) (hq : y.msb = q) :
      ((BitVec.ofBool (x + (y + (0#$k ++ BitVec.ofBool c : BitVec $n))).msb ++
          (x + (y + (0#$k ++ BitVec.ofBool c : BitVec $n))) : BitVec $m₁) ==
        (BitVec.ofBool p ++ x : BitVec $m₁) +
          ((BitVec.ofBool q ++ y : BitVec $m₁) + (0#$k₁ ++ BitVec.ofBool c : BitVec $m₁))) =
        !addOverflow x y c := by
    simp only [addOverflow, ofFlag]
    bv_decide
  @[isakit_effect] theorem $(id "overflow_adc_zero") (x : BitVec $n) (c p : Bool) (hp : x.msb = p) :
      ((BitVec.ofBool (x + (0#$k ++ BitVec.ofBool c : BitVec $n)).msb ++
          (x + (0#$k ++ BitVec.ofBool c : BitVec $n)) : BitVec $m₁) ==
        (BitVec.ofBool p ++ x : BitVec $m₁) + (0#$k₁ ++ BitVec.ofBool c : BitVec $m₁)) =
        !addOverflow x 0#$n c := by
    simp only [addOverflow, ofFlag]
    bv_decide
  @[isakit_effect] theorem $(id "overflow_adc_imm") (x i : BitVec $n) (j : BitVec $m₁) (c p : Bool)
      (hp : x.msb = p) (h : BitVec.ofBool i.msb ++ i = j) :
      ((BitVec.ofBool (x + ((0#$k ++ BitVec.ofBool c : BitVec $n) + i)).msb ++
          (x + ((0#$k ++ BitVec.ofBool c : BitVec $n) + i)) : BitVec $m₁) ==
        (BitVec.ofBool p ++ x : BitVec $m₁) + ((0#$k₁ ++ BitVec.ofBool c : BitVec $m₁) + j)) =
        !addOverflow x i c := by
    simp only [addOverflow, ofFlag]
    bv_decide
  @[isakit_effect] theorem $(id "overflow_adc_ones") (x : BitVec $n) (c d p : Bool)
      (hp : x.msb = p) (h : (!c) = d) :
      ((BitVec.ofBool (x - (0#$k ++ BitVec.ofBool d : BitVec $n)).msb ++
          (x - (0#$k ++ BitVec.ofBool d : BitVec $n)) : BitVec $m₁) ==
        (BitVec.ofBool p ++ x : BitVec $m₁) + (0#$k₁ ++ BitVec.ofBool c : BitVec $m₁) - 1#$m₁) =
        !subOverflow x 0#$n d := by
    simp only [subOverflow, ofFlag]
    bv_decide
  @[isakit_effect] theorem $(id "overflow_sbc") (x y : BitVec $n) (c d p q : Bool)
      (hp : x.msb = p) (hq : (y ^^^ BitVec.ofNat $n $ones).msb = q) (h : (!c) = d) :
      ((BitVec.ofBool (x - (y + (0#$k ++ BitVec.ofBool d : BitVec $n))).msb ++
          (x - (y + (0#$k ++ BitVec.ofBool d : BitVec $n))) : BitVec $m₁) ==
        (BitVec.ofBool p ++ x : BitVec $m₁) +
          ((BitVec.ofBool q ++ (y ^^^ BitVec.ofNat $n $ones) : BitVec $m₁) +
            (0#$k₁ ++ BitVec.ofBool c : BitVec $m₁))) = !subOverflow x y d := by
    simp only [subOverflow, ofFlag]
    bv_decide
  @[isakit_effect] theorem $(id "overflow_ngc") (y : BitVec $n) (c d q : Bool)
      (hq : (y ^^^ BitVec.ofNat $n $ones).msb = q) (h : (!c) = d) :
      ((BitVec.ofBool (-(y + (0#$k ++ BitVec.ofBool d : BitVec $n))).msb ++
          -(y + (0#$k ++ BitVec.ofBool d : BitVec $n)) : BitVec $m₁) ==
        (BitVec.ofBool q ++ (y ^^^ BitVec.ofNat $n $ones) : BitVec $m₁) +
          (0#$k₁ ++ BitVec.ofBool c : BitVec $m₁)) = !subOverflow 0#$n y d := by
    simp only [subOverflow, ofFlag]
    bv_decide
  @[isakit_effect] theorem $(id "overflow_sbb") (x y : BitVec $n) (b p q : Bool)
      (hp : x.msb = p) (hq : y.msb = q) :
      ((BitVec.ofBool (x - (y + (0#$k ++ BitVec.ofBool b : BitVec $n))).msb ++
          (x - (y + (0#$k ++ BitVec.ofBool b : BitVec $n))) : BitVec $m₁) ==
        (BitVec.ofBool p ++ x : BitVec $m₁) -
          ((BitVec.ofBool q ++ y : BitVec $m₁) + (0#$k₁ ++ BitVec.ofBool b : BitVec $m₁))) =
        !subOverflow x y b := by
    simp only [subOverflow, ofFlag]
    bv_decide
  @[isakit_effect] theorem $(id "overflow_sbb_zero") (x : BitVec $n) (b p : Bool) (hp : x.msb = p) :
      ((BitVec.ofBool (x - (0#$k ++ BitVec.ofBool b : BitVec $n)).msb ++
          (x - (0#$k ++ BitVec.ofBool b : BitVec $n)) : BitVec $m₁) ==
        (BitVec.ofBool p ++ x : BitVec $m₁) - (0#$k₁ ++ BitVec.ofBool b : BitVec $m₁)) =
        !subOverflow x 0#$n b := by
    simp only [subOverflow, ofFlag]
    bv_decide
  )

carry_lemmas 4 5 6 3 4 5
carry_lemmas 8 9 10 7 8 9
carry_lemmas 16 17 18 15 16 17
carry_lemmas 32 33 34 31 32 33
carry_lemmas 64 65 66 63 64 65

/-- A difference of a value and a sum that has it, as of `sbb` with one register. -/
@[isakit_effect] theorem sub_add_same {n : Nat} (x z : BitVec n) : x - (x + z) = -z := by
  rw [BitVec.sub_eq_add_neg, BitVec.neg_add, BitVec.sub_eq_add_neg, ← BitVec.add_assoc,
    BitVec.add_right_neg, BitVec.zero_add]

/-- A comparison of an extended value and a literal, as of an unsigned comparison
that a specification makes in more bits. -/
simproc [isakit_effect] sleLiteral (BitVec.sle _ _) := fun e => do
  let_expr BitVec.sle _ x y ← e | return .continue
  let extended? (x : Expr) := match_expr x with
    | HAppend.hAppend _ _ _ _ z a => if z.isAppOf ``BitVec.ofNat then some a else none
    | _ => none
  let (a, k, name) ← match extended? x, extended? y with
    | some a, none => pure (a, y, "sle_extended_literal")
    | none, some a => pure (a, x, "sle_literal_extended")
    | _, _ => return .continue
  let some ⟨m, v⟩ ← getBitVecValue? k | return .continue
  let n := m - 1
  unless [4, 8, 16, 32, 64].contains n && !v.msb do return .continue
  let c := toExpr (v.setWidth n)
  let wide ← mkAppOptM ``HAppend.hAppend
    #[mkApp (mkConst ``BitVec) (mkNatLit 1), mkApp (mkConst ``BitVec) (mkNatLit n),
      mkApp (mkConst ``BitVec) (mkNatLit m), none, toExpr (0#1), c]
  let h ← mkAppM (`Isakit ++ .mkSimple s!"{name}_{n}") #[a, c, k, ← decideProof (← mkEq wide k)]
  let r := (← inferType h).appArg!
  return .visit { expr := r, proof? := ← mkExpectedTypeHint h (← mkEq e r) }

end Isakit
