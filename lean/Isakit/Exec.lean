import Isakit.Attr
import Isakit.Basic
import Isakit.Memory

/-!
The lemmas and simprocs of `isakit_exec` that do not depend on a model. They
reduce the offset of the PC from the base of a program to a literal, read
arrays of the state through earlier updates, write the PC after a branch on a
symbolic condition as one `if` on the condition, decide comparisons of labels,
reduce the natural numbers of literal bitvectors and operations on literal
booleans, and read bits at literal indices of the values that models build
from parts.
-/

namespace Isakit

@[isakit_exec] theorem add_sub_cancel_left {w : Nat} (a b : BitVec w) :
    a + b - a = b := by
  rw [BitVec.add_comm, BitVec.add_sub_cancel]

attribute [isakit_exec] BitVec.sub_self BitVec.add_zero BitVec.add_assoc
  BitVec.reduceAdd BitVec.ofNat_eq_ofNat

theorem add_sub_of_sub {w : Nat} (x a b c : BitVec w) (h : a - b = c) :
    x + a - b = x + c := by
  rw [← h, BitVec.sub_eq_add_neg, BitVec.sub_eq_add_neg, BitVec.add_assoc]

theorem sub_add_of_sub {w : Nat} (x a b c : BitVec w) (h : b - a = c) :
    x - a + b = x + c := by
  rw [← h, BitVec.sub_eq_add_neg, BitVec.sub_eq_add_neg, BitVec.add_assoc,
    BitVec.add_comm (-a)]

theorem add_eq_sub {w : Nat} (x a b : BitVec w) : x + (a - b) = x - (b - a) := by
  rw [BitVec.sub_eq_add_neg x, BitVec.neg_sub, BitVec.add_comm (-b),
    ← BitVec.sub_eq_add_neg]

theorem add_sub_of_sub' {w : Nat} (x a b c : BitVec w) (h : b - a = c) :
    x + a - b = x - c := by
  rw [add_sub_of_sub x a b _ rfl, add_eq_sub, h]

theorem sub_add_of_sub' {w : Nat} (x a b c : BitVec w) (h : a - b = c) :
    x - a + b = x - c := by
  rw [sub_add_of_sub x a b _ rfl, add_eq_sub, h]

open Lean Meta Simp in
/-- Combines the literals of an addition and a subtraction, as of the offset of
the PC and a negative displacement, into one of them with the smaller
literal. -/
def combineLiterals (e x a b : Expr) (add sub : Name) (fwd : Bool) :
    SimpM Step := do
  let some ⟨w, av⟩ ← getBitVecValue? a | return .continue
  let some ⟨w', bv⟩ ← getBitVecValue? b | return .continue
  if hw : w' = w then
    let bv := hw ▸ bv
    -- The sum of the two literals with their signs, and its negation.
    let up := if fwd then av - bv else bv - av
    let down := -up
    let (thm, op, c, l, r) := if up.toNat ≤ down.toNat
      then (add, ``HAdd.hAdd, up, if fwd then a else b, if fwd then b else a)
      else (sub, ``HSub.hSub, down, if fwd then b else a, if fwd then a else b)
    let c := toExpr c
    let h ← mkDecideProof (← mkEq (← mkAppM ``HSub.hSub #[l, r]) c)
    let new ← mkAppM op #[x, c]
    let proof := mkAppN (mkConst thm) #[toExpr w, x, a, b, c, h]
    return .visit { expr := new, proof? := ← mkExpectedTypeHint proof (← mkEq e new) }
  return .continue

simproc [isakit_exec] reduceAddSub ((_ + _ - _ : BitVec _)) := fun e => do
  let_expr HSub.hSub _ _ _ _ y b ← e | return .continue
  let_expr HAdd.hAdd _ _ _ _ x a ← y | return .continue
  combineLiterals e x a b ``add_sub_of_sub ``add_sub_of_sub' true

simproc [isakit_exec] reduceSubAdd ((_ - _ + _ : BitVec _)) := fun e => do
  let_expr HAdd.hAdd _ _ _ _ y b ← e | return .continue
  let_expr HSub.hSub _ _ _ _ x a ← y | return .continue
  combineLiterals e x a b ``sub_add_of_sub ``sub_add_of_sub' false

open Lean Meta Simp in
/-- Reads the element at a literal index of an array through updates at
literal indices, with the decidable equality of bitvectors. The element found
is definitionally equal to the read, so the proof term records no step for
each update that the read passes. -/
dsimproc [isakit_exec] reduceUpdate (update _ _ _ _) := fun e => do
  let_expr update _ _ inst f i v j ← e | return .continue
  unless inst.isAppOfArity ``instDecidableEqBitVec 1 do
    return .continue
  let some ⟨_, iv⟩ ← getBitVecValue? i | return .continue
  let some ⟨_, jv⟩ ← getBitVecValue? j | return .continue
  if iv.toNat == jv.toNat then
    return .visit v
  return .visit (mkApp f j)

@[isakit_exec] theorem ite_ite_same_then {α : Type} {c : Prop} [Decidable c]
    (a b d : α) : (if c then (if c then a else b) else d) = if c then a else d := by
  by_cases h : c <;> simp [h]

@[isakit_exec] theorem ite_ite_same_else {α : Type} {c : Prop} [Decidable c]
    (a b d : α) : (if c then a else (if c then b else d)) = if c then a else d := by
  by_cases h : c <;> simp [h]

attribute [isakit_exec] ite_eq_left_iff ite_eq_right_iff imp_false ite_not
  reduceIte reduceCtorEq

/-! Comparisons of labels with `==` become equations that `reduceCtorEq`
decides, and the natural number of a literal bitvector, which a `match` on a
count of accesses takes, becomes a literal. -/
attribute [isakit_exec] beq_iff_eq bne_iff_ne BitVec.reduceToNat

/-! Operations on literal booleans reduce, a comparison of a term with itself
holds, and a boolean that becomes a bitvector of one bit, as a flag does
when a model writes it to a register, reduces to a literal. -/
attribute [isakit_exec] Bool.false_xor Bool.true_xor Bool.xor_false
  Bool.xor_true Bool.not_false Bool.not_true Bool.and_true Bool.true_and
  Bool.and_false Bool.false_and Bool.or_true Bool.true_or Bool.or_false
  Bool.false_or Bool.false_eq_true beq_self_eq_true eq_self and_self
  BitVec.ofBool_false BitVec.ofBool_true BitVec.reduceSetWidth

theorem getLsbD_append_of_lt {n m : Nat} (x : BitVec n) (y : BitVec m) (i : Nat)
    (h : i < m) : (x ++ y).getLsbD i = y.getLsbD i := by
  simp [BitVec.getLsbD_append, h]

theorem getLsbD_append_of_add {n m : Nat} (x : BitVec n) (y : BitVec m)
    (i j : Nat) (h : m + j = i) : (x ++ y).getLsbD i = x.getLsbD j := by
  rw [BitVec.getLsbD_append]
  simp only [show ¬i < m by omega, reduceIte]
  congr 1
  omega

theorem getLsbD_extractLsb'_of_add {n : Nat} (s l : Nat) (x : BitVec n)
    (i j : Nat) (h : i < l) (h' : s + i = j) :
    (BitVec.extractLsb' s l x).getLsbD i = x.getLsbD j := by
  simp [h, h']

theorem getLsbD_extractLsb'_of_le {n : Nat} (s l : Nat) (x : BitVec n) (i : Nat)
    (h : l ≤ i) : (BitVec.extractLsb' s l x).getLsbD i = false := by
  simp [BitVec.getLsbD_extractLsb', show ¬i < l by omega]

theorem getLsbD_ofBool_zero (b : Bool) : (BitVec.ofBool b).getLsbD 0 = b := by
  cases b <;> rfl

open Lean Meta Simp in
/-- Reads the bit at a literal index of a literal, an append, an extract, or a
boolean. The width of the read may be a different form of the width of its
operand, as when a model writes an append to a field, which keeps
`BitVec.getLsbD_append` from applying as a simp lemma. -/
simproc [isakit_exec] reduceGetLsbD (BitVec.getLsbD _ _) := fun e => do
  let_expr BitVec.getLsbD _ x i ← e | return .continue
  let some iv ← Nat.fromExpr? i | return .continue
  let decideProof (p : Expr) : MetaM Expr := mkDecideProof p
  if let some ⟨_, v⟩ ← getBitVecValue? x then
    let b := toExpr (v.getLsbD iv)
    let proof ← decideProof (← mkEq e b)
    return .done { expr := b, proof? := some proof }
  match_expr x with
  | HAppend.hAppend _ ty _ _ a y =>
    let_expr BitVec m ← ty | return .continue
    let some mv ← evalNat m |>.run | return .continue
    if iv < mv then
      let proof ← mkAppM ``getLsbD_append_of_lt
        #[a, y, i, ← decideProof (← mkAppM ``LT.lt #[i, m])]
      return .visit { expr := ← mkAppM ``BitVec.getLsbD #[y, i], proof? := proof }
    let j := mkNatLit (iv - mv)
    let proof ← mkAppM ``getLsbD_append_of_add
      #[a, y, i, j, ← decideProof (← mkEq (← mkAppM ``HAdd.hAdd #[m, j]) i)]
    return .visit { expr := ← mkAppM ``BitVec.getLsbD #[a, j], proof? := proof }
  | BitVec.extractLsb' _ s l y =>
    let some sv ← evalNat s |>.run | return .continue
    let some lv ← evalNat l |>.run | return .continue
    if iv < lv then
      let j := mkNatLit (sv + iv)
      let proof ← mkAppM ``getLsbD_extractLsb'_of_add
        #[s, l, y, i, j, ← decideProof (← mkAppM ``LT.lt #[i, l]),
          ← decideProof (← mkEq (← mkAppM ``HAdd.hAdd #[s, i]) j)]
      return .visit { expr := ← mkAppM ``BitVec.getLsbD #[y, j], proof? := proof }
    let proof ← mkAppM ``getLsbD_extractLsb'_of_le
      #[s, l, y, i, ← decideProof (← mkAppM ``LE.le #[l, i])]
    return .done { expr := toExpr false, proof? := proof }
  | BitVec.ofBool b =>
    if iv != 0 then return .continue
    return .visit { expr := b, proof? := ← mkAppM ``getLsbD_ofBool_zero #[b] }
  | _ => return .continue

end Isakit
