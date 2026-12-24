import Isakit.Exec
import Std.Tactic.BVDecide

/-!
The values that a linker writes into the fields of instructions, for the models of
object files that refer to symbols. The address of a symbol is a variable, and so is
the value of each field.
-/

namespace Isakit

/-- The first address of the page of 4 KiB that holds `a`. -/
def page (a : BitVec 64) : BitVec 64 := a.extractLsb' 12 52 ++ 0#12

/-- The offset of `a` in its page of 4 KiB. -/
def pageOffset (a : BitVec 64) : BitVec 64 := 0#52 ++ a.extractLsb' 0 12

/-- `v` is a signed number of `n` bits and a multiple of `2 ^ k`, as the linker requires
of a value that it writes without the low `k` bits. -/
def Fits (n k : Nat) (v : BitVec 64) : Prop :=
  (v.extractLsb' 0 n).signExtend 64 = v ∧ v.extractLsb' 0 k = 0#k

attribute [bv_normalize] page pageOffset

open Lean Meta Simp in
/-- Reduces the page of a literal address, or the offset in it. The proof decides the
equation, so that the kernel does not unfold it in a larger term. -/
def reduceAddress (f : BitVec 64 → BitVec 64) (e : Expr) : SimpM Step := do
  let some ⟨_, a⟩ ← getBitVecValue? e.appArg! | return .continue
  let value := toExpr (f (a.setWidth 64))
  return .done { expr := value, proof? := ← mkDecideProof (← mkEq e value) }

simproc [isakit_exec] reducePage (page _) := reduceAddress page
simproc [isakit_exec] reducePageOffset (pageOffset _) := reduceAddress pageOffset

@[isakit_exec] theorem page_eq (a : BitVec 64) :
    @HAppend.hAppend (BitVec 52) (BitVec 12) (BitVec 64) _ (a.extractLsb' 12 52) 0#12 =
      page a := rfl

@[isakit_exec] theorem page_add_offset (a : BitVec 64) : page a + pageOffset a = a := by
  unfold page pageOffset
  bv_decide

open Lean Meta Simp in
/-- Adds the literals before a distance, as those of the offset of an instruction and of
its length. -/
simproc [isakit_exec] addLiterals ((_ + (_ + _) : BitVec _)) := fun e => do
  let_expr HAdd.hAdd _ _ _ _ a y ← e | return .continue
  let_expr HAdd.hAdd _ _ _ _ b x ← y | return .continue
  let some ⟨w, av⟩ ← getBitVecValue? a | return .continue
  let some ⟨w', bv⟩ ← getBitVecValue? b | return .continue
  if hw : w' = w then
    let new ← mkAppM ``HAdd.hAdd #[toExpr (av + hw ▸ bv), x]
    let proof ← mkEqSymm (← mkAppM ``BitVec.add_assoc #[a, b, x])
    return .visit { expr := new, proof? := ← mkExpectedTypeHint proof (← mkEq e new) }
  return .continue

/-- A distance from `a` leads from there to its end. -/
@[isakit_exec high] theorem add_distance {w : Nat} (a b : BitVec w) : a + (b - a) = b := by
  rw [BitVec.add_comm, BitVec.sub_add_cancel]

@[isakit_exec high] theorem add_add_distance {w : Nat} (a b c : BitVec w) :
    a + (b + (c - (a + b))) = c := by
  rw [← BitVec.add_assoc, add_distance]

end Isakit
