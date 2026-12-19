import Isakit.Attr
import Isakit.Basic
import Isakit.Memory

/-!
The lemmas and simprocs of `isakit_exec` that do not depend on a model. They
reduce the offset of the PC from the base of a program to a literal, read
arrays of the state through earlier updates, write the PC after a branch on a
symbolic condition as one `if` on the condition, decide comparisons of labels,
and reduce the natural numbers of literal bitvectors.
-/

namespace Isakit

@[isakit_exec] theorem add_sub_cancel_left {w : Nat} (a b : BitVec w) :
    a + b - a = b := by
  rw [BitVec.add_comm, BitVec.add_sub_cancel]

attribute [isakit_exec] BitVec.sub_self BitVec.add_assoc BitVec.reduceAdd
  BitVec.ofNat_eq_ofNat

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

end Isakit
