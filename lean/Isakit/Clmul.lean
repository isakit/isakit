import Std.Tactic.BVDecide

/-!
Carry-less multiplication, the product of bitvectors as polynomials over
GF(2), which models generate for the polynomial multiplication of the
specification. The width of the result is an argument, so that a product has
a literal width for `bv_decide`.
-/

namespace Isakit

/-- The exclusive or of `b` shifted left by `i`, for each set bit `i` of `a`
below `k`. -/
def clmulAcc {m w : Nat} (a : BitVec m) (b : BitVec w) : (k : Nat) → BitVec w
  | 0 => 0#w
  | i + 1 => clmulAcc a b i ^^^ (if a.getLsbD i then b <<< i else 0#w)

/-- The carry-less product of `a` and `b` at width `w`: the exclusive or of
`b`, zero extended to `w` bits and shifted left by `i`, for each set bit `i`
of `a`. At the width `m + n` it is the polynomial product. -/
def clmul {m n : Nat} (w : Nat) (a : BitVec m) (b : BitVec n) : BitVec w :=
  clmulAcc a (b.setWidth w) m

private theorem xor_xor_xor {w : Nat} (a b c d : BitVec w) :
    (a ^^^ b) ^^^ (c ^^^ d) = (a ^^^ c) ^^^ (b ^^^ d) := by
  rw [BitVec.xor_assoc, ← BitVec.xor_assoc b, BitVec.xor_comm b c,
    BitVec.xor_assoc c, ← BitVec.xor_assoc]

theorem clmulAcc_zero_right {m w : Nat} (a : BitVec m) (k : Nat) :
    clmulAcc a 0#w k = 0#w := by
  induction k with
  | zero => rfl
  | succ k ih => simp [clmulAcc, ih, BitVec.zero_shiftLeft]

theorem clmulAcc_xor_right {m w : Nat} (a : BitVec m) (b c : BitVec w)
    (k : Nat) : clmulAcc a (b ^^^ c) k = clmulAcc a b k ^^^ clmulAcc a c k := by
  induction k with
  | zero => simp [clmulAcc]
  | succ k ih =>
    simp only [clmulAcc, ih]
    by_cases h : a.getLsbD k
    · simp only [h, ite_true, BitVec.shiftLeft_xor_distrib, xor_xor_xor]
    · simp [h]

theorem clmulAcc_xor_left {m w : Nat} (a a' : BitVec m) (b : BitVec w)
    (k : Nat) :
    clmulAcc (a ^^^ a') b k = clmulAcc a b k ^^^ clmulAcc a' b k := by
  induction k with
  | zero => simp [clmulAcc]
  | succ k ih =>
    simp only [clmulAcc, ih, BitVec.getLsbD_xor]
    rw [xor_xor_xor]
    congr 1
    by_cases h : a.getLsbD k <;> by_cases h' : a'.getLsbD k <;> simp [h, h']

theorem clmulAcc_zero_left {m w : Nat} (b : BitVec w) (k : Nat) :
    clmulAcc 0#m b k = 0#w := by
  induction k with
  | zero => rfl
  | succ k ih => simp [clmulAcc, ih]

@[simp] theorem clmul_zero_left {m n : Nat} (w : Nat) (b : BitVec n) :
    clmul w 0#m b = 0#w :=
  clmulAcc_zero_left _ m

@[simp] theorem clmul_zero_right {m n : Nat} (w : Nat) (a : BitVec m) :
    clmul w a 0#n = 0#w := by
  simp [clmul, clmulAcc_zero_right]

theorem clmul_xor_left {m n : Nat} (w : Nat) (a a' : BitVec m)
    (b : BitVec n) : clmul w (a ^^^ a') b = clmul w a b ^^^ clmul w a' b :=
  clmulAcc_xor_left a a' _ m

theorem clmul_xor_right {m n : Nat} (w : Nat) (a : BitVec m)
    (b b' : BitVec n) :
    clmul w a (b ^^^ b') = clmul w a b ^^^ clmul w a b' := by
  simp only [clmul, BitVec.setWidth_xor, clmulAcc_xor_right]

/-- The accumulation as a left fold over the bits of `a`, the form of a
specification that loops over the bits. -/
theorem clmulAcc_eq_foldl {m w : Nat} (a : BitVec m) (b : BitVec w) (k : Nat) :
    clmulAcc a b k =
      (List.range k).foldl
        (fun acc i => if a.getLsbD i then acc ^^^ (b <<< i) else acc) 0#w := by
  induction k with
  | zero => rfl
  | succ k ih =>
    rw [List.range_succ, List.foldl_append, ← ih]
    by_cases h : a.getLsbD k <;> simp [clmulAcc, h]

theorem clmul_eq_foldl {m n : Nat} (w : Nat) (a : BitVec m) (b : BitVec n) :
    clmul w a b =
      (List.range m).foldl
        (fun acc i => if a.getLsbD i then acc ^^^ (b.setWidth w <<< i) else acc)
        0#w :=
  clmulAcc_eq_foldl a _ m

end Isakit
